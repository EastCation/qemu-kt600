import collections
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import zipfile

root = Path('F:/Temp/opencode/kt600-fx5600-release')
repo = Path('F:/Temp/opencode/kt600-fx5600-repo')
src = Path('H:/qemu-kt600')
mingw = Path('H:/MSYS2-MINGW64-Portable/mingw64')
pkg = root / 'pack/KT600-FX5600-Experimental-win64'
assets = root / 'assets'
pkg.mkdir(parents=True, exist_ok=True)

def copy(a, b):
    b.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(a, b)

def sha(p):
    h = hashlib.sha256()
    with p.open('rb') as f:
        for data in iter(lambda: f.read(1024*1024), b''):
            h.update(data)
    return h.hexdigest()

exe = Path('F:/Longhorn 4074 test/qemu-system-nv31-flip.exe')
copy(exe, pkg / 'qemu-system-x86_64.exe')
copy(src / 'build/qemu-img.exe', pkg / 'qemu-img.exe')
queue = collections.deque([pkg/'qemu-system-x86_64.exe', pkg/'qemu-img.exe'])
# SDL2 is sdl2-compat here: SDL3 is loaded dynamically, not in the PE imports.
copy(mingw/'bin/SDL3.dll', pkg/'SDL3.dll')
queue.append(pkg/'SDL3.dll')
seen = set()
system = set()
while queue:
    path = queue.popleft()
    text = subprocess.check_output([str(mingw/'bin/objdump.exe'), '-p', str(path)], text=True)
    for name in re.findall(r'DLL Name:\s*(\S+)', text):
        if name.lower() in seen:
            continue
        seen.add(name.lower())
        origin = mingw / 'bin' / name
        if origin.exists():
            dest = pkg/name
            copy(origin, dest)
            queue.append(dest)
        else:
            if not (Path(os.environ['SystemRoot'])/'System32'/name).exists() and not name.lower().startswith(('api-ms-', 'ext-ms-')):
                raise RuntimeError(f'Unresolved dependency: {name}')
            system.add(name)

# x86 PC firmware and data, with their existing source/license notices.
firmware = ['bios.bin', 'bios-256k.bin', 'bios-microvm.bin', 'vgabios.bin',
            'vgabios-cirrus.bin', 'vgabios-stdvga.bin', 'vgabios-vmware.bin',
            'vgabios-virtio.bin', 'kvmvapic.bin', 'linuxboot.bin', 'linuxboot_dma.bin',
            'multiboot.bin', 'multiboot_dma.bin', 'pvh.bin', 'README']
for name in firmware:
    if (src/'pc-bios'/name).exists():
        copy(src/'pc-bios'/name, pkg/'pc-bios'/name)
if (src/'pc-bios/keymaps').exists():
    shutil.copytree(src/'pc-bios/keymaps', pkg/'pc-bios/keymaps', dirs_exist_ok=True)
copy(Path('F:/Temp/opencode/kt600-0410/bios.bin'), pkg/'firmware/bios.bin')
for name in ['COPYING', 'COPYING.LIB']:
    copy(src/name, pkg/'licenses'/name)
shutil.copytree(Path('F:/Temp/opencode/kt600-rv350/releases/KT600-RV350-Longhorn4074-local-20261227/licenses/mingw'),
                pkg/'licenses/mingw', dirs_exist_ok=True)
for path in (repo/'packaging/fx5600').iterdir():
    if path.is_file():
        copy(path, pkg/path.name)
copy(assets/'qemu-fx5600-experimental.patch', pkg/'source/qemu-fx5600-experimental.patch')
copy(repo/'patches/seaawardbios-kt600.patch', pkg/'source/seaawardbios-kt600.patch')
copy(repo/'NOTICE.md', pkg/'licenses/PROJECT-NOTICE.md')

options = json.loads((src/'build/meson-info/intro-buildoptions.json').read_text())
build_options = {o['name']:o['value'] for o in options if o['section'] in ('user','core')}
(pkg/'source/build-options.json').write_text(json.dumps(build_options, indent=2)+'\n')
copy(src/'build/config-host.mak', pkg/'source/config-host.mak')
copy(src/'build/qemu-version.h', pkg/'source/qemu-version.h')
copy(root/'source-tree.txt', pkg/'source/source-tree.txt')
for backend in ['cpu','0','1']:
    copy(Path(f'F:/Temp/opencode/nv31-xp/aero-flip-{backend}.log'), pkg/f'validation/nv31-{backend}.log')

packages = subprocess.check_output(['H:/MSYS2-MINGW64-Portable/usr/bin/bash.exe', '--noprofile', '--norc',
    '-c', 'PATH=/mingw64/bin:/usr/bin:$PATH pacman -Q'], text=True)
packages = '\n'.join(line for line in packages.splitlines() if line.startswith('mingw-w64-x86_64-'))+'\n'
(pkg/'source/msys2-packages.txt').write_text(packages)
(pkg/'source/THIRD-PARTY-SOURCES.txt').write_text('''QEMU corresponding main source: qemu-fx5600-source.zip, alongside this release.
QEMU base: https://github.com/qemu/qemu/tree/f210851c08
QEMU submodules and firmware sources: .gitmodules and pc-bios/README in the source archive.
Board firmware: https://github.com/EastCation/SeaAwardBIOS
Board firmware patch: source/seaawardbios-kt600.patch (also in the distribution repository).
MSYS2 MinGW libraries: https://github.com/msys2/MINGW-packages
Installed package versions: source/msys2-packages.txt
MSYS2 binary package archive and source recipes: https://packages.msys2.org/
Library license texts: licenses/mingw/
Vulkan loader and GPU driver: supplied by the host GPU vendor; not bundled.
''')
metadata = f'''MoeRain C-KT600L - Experimental FX5600 / NV31
Release: v0.4.11-fx5600-experimental
QEMU base: f210851c08
Local base: 9f1af72cfb72f6357f30c107dcf92cc0abf31cb5
Snapshot tree: {(root/'source-tree.txt').read_text().strip()}
Tested QEMU executable SHA256: {sha(exe)}
Packaged QEMU executable SHA256: {sha(pkg/'qemu-system-x86_64.exe')}
The tested executable is copied byte-for-byte without stripping or relinking.
Source ZIP and combined patch include the current KT600/Voodoo3/RV350/SDL/NV31 snapshot.
NV31 qtest: CPU, NVIDIA RTX 4060 Laptop and AMD Radeon 780M each 20/20.
Longhorn 4074 Aero: user confirmed mouse normal and flicker resolved.
120 subsequent desktop samples contained no previous taskbar/sidebar missing-region signature.
Experimental AI-assisted personal fork; not an official QEMU release or upstream contribution.
'''
(pkg/'BUILD-INFO.txt').write_text(metadata)
(pkg/'source/windows-system-dlls.txt').write_text('\n'.join(sorted(system))+'\n')
assert sha(exe) == sha(pkg/'qemu-system-x86_64.exe')

manifest = []
for path in sorted(pkg.rglob('*')):
    if path.is_file() and path.name != 'manifest-sha256.txt':
        manifest.append(f'{sha(path)}  {path.relative_to(pkg).as_posix()}')
(pkg/'manifest-sha256.txt').write_text('\n'.join(manifest)+'\n')
zip_path = assets/'KT600-FX5600-Experimental-win64.zip'
with zipfile.ZipFile(zip_path, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=6) as z:
    for path in sorted(pkg.rglob('*')):
        if path.is_file():
            z.write(path, path.relative_to(pkg.parent).as_posix())
print('Packaged:', zip_path, zip_path.stat().st_size)
print('DLLs:', len(list(pkg.glob('*.dll'))))
print('Tested EXE SHA256:', sha(exe))
