"""Package the tested RV350 build and an explicit source tree; no guest files."""
import argparse
from collections import deque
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


def copy(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'output', 'mingw'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--tree', required=True)
    parser.add_argument('--qemu', type=Path, required=True, help='Exact guest-accepted QEMU executable')
    args = parser.parse_args()
    src, out, mingw = args.source.resolve(), args.output.resolve(), args.mingw.resolve()
    repo = Path(__file__).resolve().parents[2]
    assets = out/'assets'
    pkg = out/'pack/KT600-RV350-win64'
    assets.mkdir(parents=True, exist_ok=True)
    pkg.mkdir(parents=True, exist_ok=False)
    runtime = pkg/'runtime'
    runtime.mkdir()
    patch = assets/'qemu-kt600-rv350.patch'
    with patch.open('wb') as stream:
        subprocess.run(['git','-C',str(src),'diff','--binary','f210851c08',args.tree],
                       stdout=stream, check=True)
    subprocess.run(['git','-C',str(src),'archive','--format=zip',
                    '--prefix=qemu-kt600-rv350/','-o',str(assets/'qemu-kt600-rv350-source.zip'),
                    args.tree], check=True)
    # Verify the complete patch reconstructs exactly the captured tree.
    env = dict(os.environ, GIT_INDEX_FILE=str(out/'patch-verify.index'))
    def git(*options):
        return subprocess.check_output(['git','-C',str(src),*options], env=env).decode().strip()
    git('read-tree','f210851c08')
    git('apply','--cached','--whitespace=nowarn',str(patch))
    assert git('write-tree') == args.tree
    copy(patch, repo/'patches'/patch.name)
    queue = deque()
    for name in ('qemu-system-x86_64.exe','qemu-img.exe'):
        copy(args.qemu if name == 'qemu-system-x86_64.exe' else src/'build'/name, runtime/name)
        queue.append(runtime/name)
    # SDL2-compat loads SDL3 dynamically.
    copy(mingw/'bin/SDL3.dll',runtime/'SDL3.dll')
    queue.append(runtime/'SDL3.dll')
    seen, system = set(), set()
    while queue:
        binary = queue.popleft()
        imports = subprocess.check_output([str(mingw/'bin/objdump.exe'),'-p',str(binary)], text=True)
        for name in re.findall(r'DLL Name:\s*(\S+)',imports):
            if name.lower() in seen:
                continue
            seen.add(name.lower())
            dependency = mingw/'bin'/name
            if dependency.exists():
                copy(dependency,runtime/name)
                queue.append(runtime/name)
            else:
                assert (Path(os.environ['SystemRoot'])/'System32'/name).exists() or name.lower().startswith(('api-ms-','ext-ms-')), name
                system.add(name)
    for name in ('bios.bin','bios-256k.bin','bios-microvm.bin','vgabios.bin',
                 'vgabios-cirrus.bin','vgabios-stdvga.bin','vgabios-vmware.bin',
                 'vgabios-virtio.bin','kvmvapic.bin','linuxboot.bin','linuxboot_dma.bin',
                 'multiboot.bin','multiboot_dma.bin','pvh.bin','README'):
        if (src/'pc-bios'/name).exists():
            copy(src/'pc-bios'/name,runtime/'pc-bios'/name)
    shutil.copytree(src/'pc-bios/keymaps',runtime/'pc-bios/keymaps')
    copy(repo/'bios/bios.bin',runtime/'bios.bin')
    shutil.copytree(mingw/'share/licenses',pkg/'licenses/mingw')
    for name in ('COPYING','COPYING.LIB'):
        copy(src/name,pkg/'licenses'/name)
    copy(repo/'NOTICE.md',pkg/'licenses/PROJECT-NOTICE.md')
    for name in ('Run-RV350.cmd','Run-Vista.cmd','Run-Win7.cmd',
                 'Run-Longhorn5219.cmd','README-RV350.zh-CN.md'):
        copy(Path(__file__).parent/name,pkg/name)
        if name.endswith('.cmd'):
            p = pkg/name
            p.write_bytes(p.read_bytes().replace(b'\r\n',b'\n').replace(b'\n',b'\r\n'))
    copy(patch,pkg/'source'/patch.name)
    root_readme = pkg/'README-RV350.zh-CN.md'
    root_readme.write_text(root_readme.read_text(encoding='utf-8').replace(
        '(../../docs/images/', '(docs/images/'),encoding='utf-8')
    copy(repo/'docs/rv350-release.zh-CN.md',pkg/'docs/rv350-release.zh-CN.md')
    copy(repo/'docs/rv350-vulkan.zh-CN.md',pkg/'docs/rv350-vulkan.zh-CN.md')
    for name in ('rv350-5219-chess-vulkan.png','rv350-5219-chess-cpu.png'):
        copy(repo/'docs/images'/name,pkg/'docs/images'/name)
    readme = pkg/'docs/README-RV350.zh-CN.md'
    copy(pkg/'README-RV350.zh-CN.md',readme)
    readme.write_text(readme.read_text(encoding='utf-8').replace(
        '(docs/images/', '(images/'),encoding='utf-8')
    release_doc = pkg/'docs/rv350-release.zh-CN.md'
    release_doc.write_text(release_doc.read_text(encoding='utf-8').replace(
        '../packaging/rv350/README-RV350.zh-CN.md', 'README-RV350.zh-CN.md'),
        encoding='utf-8')
    copy(repo/'patches/seaawardbios-kt600.patch',pkg/'source/seaawardbios-kt600.patch')
    for name in ('config-host.mak','config.status','qemu-version.h'):
        copy(src/'build'/name,pkg/'source'/name)
    options = json.loads((src/'build/meson-info/intro-buildoptions.json').read_text())
    (pkg/'source/build-options.json').write_text(json.dumps(
        {v['name']:v['value'] for v in options if v['section'] in ('user','core')},indent=2)+'\n')
    (pkg/'source/source-tree.txt').write_text(args.tree+'\n')
    (pkg/'source/windows-system-dlls.txt').write_text('\n'.join(sorted(system))+'\n')
    packages = subprocess.check_output([str(mingw.parent/'usr/bin/bash.exe'),
        '--noprofile','--norc','-c','PATH=/mingw64/bin:/usr/bin:$PATH pacman -Q'],text=True)
    (pkg/'source/msys2-packages.txt').write_text('\n'.join(
        s for s in packages.splitlines() if s.startswith('mingw-w64-x86_64-'))+'\n')
    (pkg/'source/THIRD-PARTY-SOURCES.txt').write_text('''Corresponding QEMU source: qemu-kt600-rv350-source.zip alongside this release.
Base: https://github.com/qemu/qemu/tree/f210851c08
Submodules/firmware sources: .gitmodules and pc-bios/README in the source archive.
Board firmware: https://github.com/EastCation/SeaAwardBIOS
Board firmware patch: source/seaawardbios-kt600.patch
MSYS2 library source recipes: https://github.com/msys2/MINGW-packages
Installed versions: source/msys2-packages.txt; licenses: licenses/mingw/
Voodoo3: https://github.com/Falke3434/QEmu-3Dfx-Voodoo-3-Port and 86Box; see notices in source.
Host Vulkan loader/GPU driver: host vendor supplied, not bundled.
No proprietary GPU ROM, guest disk, guest driver, or Windows image is bundled.
''')
    exe_hash = sha(runtime/'qemu-system-x86_64.exe')
    assert exe_hash == sha(args.qemu)
    (pkg/'BUILD-INFO.txt').write_text(f'''RV350 Universal - 2027-01-02
Base: QEMU v11.2.0-rc3 f210851c08
Source tree: {args.tree}
QEMU executable SHA256: {exe_hash}
Tested executable copied without stripping or relinking.
Longhorn 5219: TCG; Vista/Windows 7: WHPX. RV350 Vulkan by default.
CPU rasterization selectable; AGP and SDL software presentation by default.
User-provided disk opened directly; no automatic backup or overlay creation.
CPU vertex/2D/scanout paths and unsupported-state fallbacks remain.
Source retains existing platform, audio, NV31, Voodoo3, and printer experiments.
PPPoE remains a separate optional patch, not compiled into this executable.
AI-assisted independent downstream project; not an official QEMU release.
''')
    shutil.copytree(out/'validation',pkg/'validation')
    manifest = [f'{sha(p)}  {p.relative_to(pkg).as_posix()}' for p in sorted(pkg.rglob('*')) if p.is_file()]
    (pkg/'manifest-sha256.txt').write_text('\n'.join(manifest)+'\n')
    archive = assets/'KT600-RV350-win64.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
        for p in sorted(pkg.rglob('*')):
            if p.is_file():
                z.write(p,p.relative_to(pkg.parent).as_posix())
    print(json.dumps(dict(archive=str(archive),exe_sha256=exe_hash,source_tree=args.tree,
                          dll_count=len(list(runtime.glob('*.dll'))))))


if __name__ == '__main__':
    main()
