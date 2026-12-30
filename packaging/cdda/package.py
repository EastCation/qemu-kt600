"""Build the Windows CDDA distribution from an explicitly captured Git tree."""
import argparse
import collections
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import zipfile


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ['source', 'output', 'mingw', 'licenses', 'firmware']:
        parser.add_argument('--' + name, required=True, type=Path)
    parser.add_argument('--tree', required=True)
    args = parser.parse_args()
    src = args.source.resolve()
    out = args.output.resolve()
    repo = Path(__file__).resolve().parents[2]
    assets = out / 'assets'
    assets.mkdir(parents=True, exist_ok=True)
    pkg = out / 'pack/KT600-CDDA-Audio-win64'
    pkg.mkdir(parents=True, exist_ok=False)
    runtime = pkg / 'runtime'
    runtime.mkdir()

    def copy(a, b):
        b.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(a, b)

    patch = assets / 'qemu-kt600-cdda-audio.patch'
    with patch.open('wb') as stream:
        subprocess.run(['git', '-C', str(src), 'diff', '--binary', 'f210851c08', args.tree],
                       stdout=stream, check=True)
    subprocess.run(['git', '-C', str(src), 'archive', '--format=zip',
                    '--prefix=qemu-kt600-cdda-audio/', '-o',
                    str(assets / 'qemu-kt600-cdda-audio-source.zip'), args.tree], check=True)
    copy(patch, repo / 'patches' / patch.name)
    queue = collections.deque()
    for name in ['qemu-system-x86_64.exe', 'qemu-img.exe']:
        copy(src / 'build' / name, runtime / name)
        queue.append(runtime / name)
    # sdl2-compat loads SDL3 dynamically, so it must be an explicit dependency.
    copy(args.mingw / 'bin/SDL3.dll', runtime / 'SDL3.dll')
    queue.append(runtime / 'SDL3.dll')
    seen = set()
    system = set()
    while queue:
        binary = queue.popleft()
        imports = subprocess.check_output([str(args.mingw / 'bin/objdump.exe'),
                                           '-p', str(binary)], text=True)
        for name in re.findall(r'DLL Name:\s*(\S+)', imports):
            if name.lower() in seen:
                continue
            seen.add(name.lower())
            dependency = args.mingw / 'bin' / name
            if dependency.exists():
                copy(dependency, runtime / name)
                queue.append(runtime / name)
            else:
                if not (Path(os.environ['SystemRoot']) / 'System32' / name).exists() and not name.lower().startswith(('api-ms-', 'ext-ms-')):
                    raise RuntimeError('Unresolved dependency: ' + name)
                system.add(name)
    firmware = ['bios.bin', 'bios-256k.bin', 'bios-microvm.bin', 'vgabios.bin',
                'vgabios-cirrus.bin', 'vgabios-stdvga.bin', 'vgabios-vmware.bin',
                'vgabios-virtio.bin', 'kvmvapic.bin', 'linuxboot.bin', 'linuxboot_dma.bin',
                'multiboot.bin', 'multiboot_dma.bin', 'pvh.bin', 'README']
    for name in firmware:
        if (src / 'pc-bios' / name).exists():
            copy(src / 'pc-bios' / name, runtime / 'pc-bios' / name)
    shutil.copytree(src / 'pc-bios/keymaps', runtime / 'pc-bios/keymaps')
    copy(args.firmware, runtime / 'bios.bin')
    shutil.copytree(args.licenses, pkg / 'licenses/mingw')
    for name in ['COPYING', 'COPYING.LIB']:
        copy(src / name, pkg / 'licenses' / name)
    copy(repo / 'NOTICE.md', pkg / 'licenses/PROJECT-NOTICE.md')
    for name in ['Run-CDDA-Test.cmd', 'Run-CDDA-HDA.cmd', 'README-CDDA.zh-CN.md']:
        copy(Path(__file__).parent / name, pkg / name)
    for name in ['Run-CDDA-Test.cmd', 'Run-CDDA-HDA.cmd']:
        p = pkg / name
        p.write_bytes(p.read_bytes().replace(b'\r\n', b'\n').replace(b'\n', b'\r\n'))
    copy(patch, pkg / 'source' / patch.name)
    copy(repo / 'patches/seaawardbios-kt600.patch', pkg / 'source/seaawardbios-kt600.patch')
    for name in ['config-host.mak', 'qemu-version.h']:
        copy(src / 'build' / name, pkg / 'source' / name)
    options = json.loads((src / 'build/meson-info/intro-buildoptions.json').read_text())
    (pkg / 'source/build-options.json').write_text(json.dumps(
        {v['name']: v['value'] for v in options if v['section'] in ['user', 'core']}, indent=2) + '\n')
    (pkg / 'source/source-tree.txt').write_text(args.tree + '\n')
    (pkg / 'source/windows-system-dlls.txt').write_text('\n'.join(sorted(system)) + '\n')
    bash = args.mingw.parent / 'usr/bin/bash.exe'
    packages = subprocess.check_output([str(bash), '--noprofile', '--norc', '-c',
                                       'PATH=/mingw64/bin:/usr/bin:$PATH pacman -Q'], text=True)
    (pkg / 'source/msys2-packages.txt').write_text('\n'.join(
        s for s in packages.splitlines() if s.startswith('mingw-w64-x86_64-')) + '\n')
    (pkg / 'source/THIRD-PARTY-SOURCES.txt').write_text('''QEMU corresponding source: qemu-kt600-cdda-audio-source.zip, alongside this release.
QEMU base: https://github.com/qemu/qemu/tree/f210851c08
QEMU submodules and firmware sources: .gitmodules and pc-bios/README in that archive.
Board firmware: https://github.com/EastCation/SeaAwardBIOS
Board firmware patch: source/seaawardbios-kt600.patch
MSYS2 libraries and source recipes: https://github.com/msys2/MINGW-packages
Installed versions: source/msys2-packages.txt
Library license texts: licenses/mingw/
Vulkan loader and GPU driver: supplied by the host GPU vendor; not bundled.
''')
    exe_hash = sha(runtime / 'qemu-system-x86_64.exe')
    assert exe_hash == sha(src / 'build/qemu-system-x86_64.exe')
    (pkg / 'BUILD-INFO.txt').write_text(f'''MoeRain C-KT600L v0.4.13-cdda-audio
QEMU base: f210851c08
Source snapshot tree: {args.tree}
QEMU executable SHA256: {exe_hash}
QEMU image tool SHA256: {sha(runtime / 'qemu-img.exe')}
Executables copied from the tested build without stripping or relinking.
Complete source snapshot preserves existing KT600/Voodoo3/RV350/SDL/NV31/printer experiments.
PPPoE remains a separate optional source patch and is not compiled into this binary.
Window-drag stutter, WMP silence and guest clock drift remain unresolved.
Experimental render thread and high-resolution host timer are opt-in.
AI-assisted personal fork; not an official QEMU release or upstream contribution.
''')
    shutil.copytree(out / 'validation', pkg / 'validation')
    manifest = [f'{sha(p)}  {p.relative_to(pkg).as_posix()}'
                for p in sorted(pkg.rglob('*')) if p.is_file()]
    (pkg / 'manifest-sha256.txt').write_text('\n'.join(manifest) + '\n')
    archive = assets / 'KT600-CDDA-Audio-win64.zip'
    with zipfile.ZipFile(archive, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for p in sorted(pkg.rglob('*')):
            if p.is_file():
                z.write(p, p.relative_to(pkg.parent).as_posix())
    print(json.dumps({'archive': str(archive), 'bytes': archive.stat().st_size,
                      'exe_sha256': exe_hash, 'dll_count': len(list(runtime.glob('*.dll')))}, indent=2))


if __name__ == '__main__':
    main()
