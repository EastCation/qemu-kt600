/*
 * ATI RV350 GPU address space and R100 PCI GART
 *
 * This implements the memory path used by AGP Radeon boards when QEMU exposes
 * them as conventional PCI devices.  Linux/Catalyst select the R100 PCI GART
 * (AIC_* registers, page table in guest system memory) in that configuration.
 *
 * All guest memory accesses go through QEMU's PCI DMA API and every address is
 * range-checked.  No guest address is turned into a host pointer directly.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "rv350.h"
#include "rv350_regs.h"
#include "qemu/log.h"
#include "qemu/bswap.h"
#include "hw/pci/pci.h"
#include "system/memory.h"

/*
 * Macro tiles are 256 bytes wide and 8 lines high.  This must match the
 * layout used by the display, 2D and 3D engines.
 */
uint64_t rv350_tiled_offset(uint32_t pitch, unsigned bpp, bool macro,
                            unsigned micro, unsigned x, unsigned y)
{
    uint64_t offset = 0;
    unsigned xb = x * bpp;
    unsigned micro_width = micro == 2 ? 8 : 16;
    unsigned micro_height = micro == 2 ? 4 : 2;
    unsigned tile_width = micro ? micro_width * 8 : 256;
    unsigned tile_height = micro ? micro_height * 8 : 8;

    if (macro) {
        offset = (uint64_t)(y / tile_height) * pitch * tile_height +
                 (xb / tile_width) * 2048;
        xb %= tile_width;
        y %= tile_height;
        pitch = tile_width;
    }
    if (micro) {
        return offset + (uint64_t)(y / micro_height) * pitch * micro_height +
               (xb / micro_width) * 32 +
               (y % micro_height) * micro_width + xb % micro_width;
    }
    return offset + (uint64_t)y * pitch + xb;
}

static uint32_t rv350_surface_offset(const RV350Surface *surf, uint32_t linear)
{
    uint32_t y = linear / surf->pitch;
    uint32_t x = linear % surf->pitch;

    return surf->base + rv350_tiled_offset(surf->pitch, 1, surf->macro,
                                          surf->micro, x, y);
}

static uint64_t rv350_surface_read(void *opaque, hwaddr addr, unsigned size)
{
    RV350Surface *surf = opaque;
    uint64_t value = 0;
    unsigned i;

    for (i = 0; i < size; i++) {
        uint32_t off = rv350_surface_offset(surf, addr + i);

        if (off < surf->s->vga.vram_size) {
            value |= (uint64_t)surf->s->vga.vram_ptr[off] << (i * 8);
        }
    }
    return value;
}

static void rv350_surface_write(void *opaque, hwaddr addr, uint64_t value,
                                unsigned size)
{
    RV350Surface *surf = opaque;
    unsigned i;

    for (i = 0; i < size; i++) {
        uint32_t off = rv350_surface_offset(surf, addr + i);

        if (off < surf->s->vga.vram_size) {
            surf->s->vga.vram_ptr[off] = value >> (i * 8);
            memory_region_set_dirty(&surf->s->vga.vram, off, 1);
        }
    }
}

static const MemoryRegionOps rv350_surface_ops = {
    .read = rv350_surface_read,
    .write = rv350_surface_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 1,
        .max_access_size = 8,
        .unaligned = true,
    },
    .impl = {
        .min_access_size = 1,
        .max_access_size = 8,
        .unaligned = true,
    },
};

/* Translate an offset accessed through MM_INDEX/MM_DATA. */
uint32_t rv350_surface_translate(RV350State *s, uint32_t vram_offset)
{
    int i;

    for (i = 0; i < RV350_NUM_SURFACES; i++) {
        RV350Surface *surf = &s->surface[i];

        if (surf->pitch && vram_offset >= surf->base &&
            vram_offset - surf->base < memory_region_size(&surf->mr)) {
            return rv350_surface_offset(surf, vram_offset - surf->base);
        }
    }
    return vram_offset;
}

void rv350_surface_update(RV350State *s)
{
    int i;

    memory_region_transaction_begin();
    for (i = 0; i < RV350_NUM_SURFACES; i++) {
        RV350Surface *surf = &s->surface[i];
        uint32_t info = s->regs.surface_info[i];
        uint32_t lower = s->regs.surface_lower[i];
        uint32_t upper = s->regs.surface_upper[i];
        uint32_t pitch = (info & RV350_SURF_PITCH_MASK) * 8;
        bool macro = !!(info & RV350_SURF_TILE_COLOR_MACRO);
        unsigned micro = (info & RV350_SURF_TILE_COLOR_MICRO) ?
                         ((info & (1u << 18)) ? 2 : 1) : 0;
        unsigned alignment = micro == 2 ? 64 : (micro ? 128 : 256);
        bool enable = !(s->regs.surface_cntl & RV350_SURF_TRANSLATION_DIS) &&
                       (macro || micro) &&
                       pitch && !(pitch % alignment) &&
                       upper > lower && upper < s->vga.vram_size;

        memory_region_set_enabled(&surf->mr, false);
        surf->pitch = 0;
        if (enable) {
            surf->base = lower;
            surf->pitch = pitch;
            surf->macro = macro;
            surf->micro = micro;
            memory_region_set_size(&surf->mr, (uint64_t)upper - lower + 1);
            memory_region_set_address(&surf->mr, lower);
            memory_region_set_enabled(&surf->mr, true);
        }
    }
    memory_region_transaction_commit();
}

void rv350_memory_init(RV350State *s)
{
    int i;

    memory_region_init(&s->aperture, OBJECT(s), "rv350.aperture",
                       s->vga.vram_size);
    memory_region_add_subregion(&s->aperture, 0, &s->vga.vram);
    for (i = 0; i < RV350_NUM_SURFACES; i++) {
        RV350Surface *surf = &s->surface[i];

        surf->s = s;
        memory_region_init_io(&surf->mr, OBJECT(s), &rv350_surface_ops, surf,
                              "rv350.surface", RV350_PAGE_SIZE);
        memory_region_set_enabled(&surf->mr, false);
        memory_region_add_subregion_overlap(&s->aperture, 0, &surf->mr, 1);
    }
}

void rv350_memory_reset(RV350State *s)
{
    memset(&s->gart, 0, sizeof(s->gart));
    rv350_surface_update(s);
}

static uint32_t rv350_fb_location(RV350State *s)
{
    uint32_t loc = s->regs.mc_fb_location;
    pcibus_t bar0;

    if (loc) {
        return loc;
    }

    /*
     * Until firmware programs MC_FB_LOCATION, derive the same start/top from
     * BAR0 so GPU addresses remain consistent with the VRAM aperture.
     */
    bar0 = pci_get_bar_addr(&s->pci_dev, 0);
    if (bar0 == PCI_BAR_UNMAPPED || !s->vga.vram_size) {
        return 0;
    }
    loc = ((uint32_t)(bar0 >> 16) & 0xffff) |
          (((uint32_t)((bar0 + s->vga.vram_size - 1) >> 16) & 0xffff) << 16);
    return loc;
}

bool rv350_mc_to_vram(RV350State *s, uint64_t mc_addr, size_t len,
                      uint32_t *vram_offset)
{
    uint32_t loc = rv350_fb_location(s);
    uint64_t start = (uint64_t)(loc & 0xffff) << 16;
    uint64_t top = (uint64_t)(loc & 0xffff0000) | 0xffff;
    uint64_t rel;

    if (!loc || !len || top < start || mc_addr < start || mc_addr > top ||
        (uint64_t)(len - 1) > top - mc_addr) {
        return false;
    }

    rel = mc_addr - start;
    if (rel >= s->vga.vram_size || len > s->vga.vram_size - rel) {
        return false;
    }

    if (vram_offset) {
        *vram_offset = rel;
    }
    return true;
}

void rv350_gart_update(RV350State *s)
{
    RV350GART *g = &s->gart;

    if (!(s->regs.aic_cntl & RV350_PCIGART_TRANSLATE_EN) ||
        s->regs.aic_hi_addr <= s->regs.aic_lo_addr) {
        if (g->enabled && s->debug) {
            qemu_log_mask(LOG_UNIMP,
                          "rv350[%" PRId64 "ns]: PCI GART disabled\n",
                          qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
        }
        g->enabled = false;
        g->table_base = 0;
        g->aperture_base = 0;
        g->aperture_size = 0;
        return;
    }

    g->table_base = s->regs.aic_pt_base & ~((uint64_t)RV350_PAGE_SIZE - 1);
    g->aperture_base = s->regs.aic_lo_addr;
    g->aperture_size = (uint64_t)s->regs.aic_hi_addr - s->regs.aic_lo_addr + 1;
    g->enabled = true;

    if (s->debug) {
        qemu_log_mask(LOG_UNIMP,
                      "rv350[%" PRId64 "ns]: PCI GART enabled "
                      "table=0x%08" PRIx64 " aperture=0x%08" PRIx64
                      " size=0x%08" PRIx64 "\n",
                      qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), g->table_base,
                      g->aperture_base, g->aperture_size);
    }
}

bool rv350_gart_translate(RV350State *s, uint64_t gpu_addr, uint64_t *phys)
{
    RV350GART *g = &s->gart;
    uint64_t rel, page, pte_addr;
    uint8_t raw[4];
    uint32_t pte;
    MemTxResult result;

    if (!g->enabled || gpu_addr < g->aperture_base ||
        gpu_addr - g->aperture_base >= g->aperture_size) {
        g->faults++;
        return false;
    }

    rel = gpu_addr - g->aperture_base;
    page = rel / RV350_PAGE_SIZE;
    pte_addr = g->table_base + page * sizeof(uint32_t);

    result = pci_dma_read(&s->pci_dev, pte_addr, raw, sizeof(raw));
    if (result != MEMTX_OK) {
        g->faults++;
        return false;
    }

    pte = ldl_le_p(raw);
    *phys = (uint64_t)(pte & ~(RV350_PAGE_SIZE - 1)) +
            (rel & (RV350_PAGE_SIZE - 1));
    g->translations++;
    return true;
}

int rv350_writeback(RV350State *s, uint32_t addr, uint32_t value)
{
    uint32_t le = cpu_to_le32(value);
    RV350GART *g = &s->gart;

    /* PCI drivers supply a bus address; aperture addresses still use GART. */
    if (rv350_mc_to_vram(s, addr, sizeof(le), NULL) ||
        (g->enabled && addr >= g->aperture_base &&
         addr - g->aperture_base < g->aperture_size)) {
        return rv350_gpu_write(s, addr, &le, sizeof(le));
    }
    return pci_dma_write(&s->pci_dev, addr, &le, sizeof(le)) == MEMTX_OK ?
           0 : -1;
}

int rv350_gpu_read(RV350State *s, uint64_t gpu_addr, void *buf, size_t len)
{
    uint8_t *out = buf;

    while (len) {
        uint32_t vram_off;
        uint64_t phys;
        size_t chunk = RV350_PAGE_SIZE -
                       (size_t)(gpu_addr & (RV350_PAGE_SIZE - 1));

        if (chunk > len) {
            chunk = len;
        }

        if (rv350_mc_to_vram(s, gpu_addr, chunk, &vram_off)) {
            memcpy(out, s->vga.vram_ptr + vram_off, chunk);
        } else if (!rv350_gart_translate(s, gpu_addr, &phys)) {
            return -1;
        } else if (pci_dma_read(&s->pci_dev, phys, out, chunk) != MEMTX_OK) {
            return -1;
        }

        gpu_addr += chunk;
        out += chunk;
        len -= chunk;
    }

    return 0;
}

int rv350_gpu_write(RV350State *s, uint64_t gpu_addr, const void *buf,
                    size_t len)
{
    const uint8_t *in = buf;

    while (len) {
        uint32_t vram_off;
        uint64_t phys;
        size_t chunk = RV350_PAGE_SIZE -
                       (size_t)(gpu_addr & (RV350_PAGE_SIZE - 1));

        if (chunk > len) {
            chunk = len;
        }

        if (rv350_mc_to_vram(s, gpu_addr, chunk, &vram_off)) {
            memcpy(s->vga.vram_ptr + vram_off, in, chunk);
            memory_region_set_dirty(&s->vga.vram, vram_off, chunk);
        } else if (!rv350_gart_translate(s, gpu_addr, &phys)) {
            return -1;
        } else if (pci_dma_write(&s->pci_dev, phys, in, chunk) != MEMTX_OK) {
            return -1;
        }

        gpu_addr += chunk;
        in += chunk;
        len -= chunk;
    }

    return 0;
}
