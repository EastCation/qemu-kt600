"""Verify a freshly built CDDA package, with no guest disk or proprietary ROM."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import time
import zipfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--source', type=Path, required=True)
    args = parser.parse_args()
    root = args.output.resolve()
    assets = root / 'assets'
    with zipfile.ZipFile(assets / 'KT600-CDDA-Audio-win64.zip') as archive:
        assert archive.testzip() is None
        assert not any(n.lower().endswith(('.vhd', '.qcow2', '.iso', '.mp4', '.rom', '.wav', '.mdf', '.mds'))
                       for n in archive.namelist())
        archive.extractall(root / 'extracted')
    pkg = root / 'extracted/KT600-CDDA-Audio-win64'
    runtime = pkg / 'runtime'
    env = os.environ.copy()
    system_root = os.environ['SystemRoot']
    env['PATH'] = str(runtime) + ';' + system_root + '/System32;' + system_root
    env['TEMP'] = env['TMP'] = str(root)
    exe = str(runtime / 'qemu-system-x86_64.exe')

    def run(command, **kwargs):
        p = subprocess.run(command, cwd=pkg, env=env, capture_output=True, text=True,
                           timeout=45, **kwargs)
        if p.returncode:
            raise RuntimeError(f'{command}: {p.returncode}\n{p.stdout}\n{p.stderr}')
        return p.stdout

    results = {'version': run([exe, '--version']),
               'qemu-img': run([str(runtime / 'qemu-img.exe'), '--version'])}
    assert (runtime / 'SDL2.dll').is_file() and (runtime / 'SDL3.dll').is_file()
    for line in (pkg / 'manifest-sha256.txt').read_text().splitlines():
        expected, name = line.split('  ', 1)
        assert hashlib.sha256((pkg / name).read_bytes()).hexdigest() == expected, name
    fixture = root / 'fixture'
    fixture.mkdir(exist_ok=True)
    (fixture / 'silent.bin').write_bytes(bytes(2352 * 20))
    cue = fixture / 'silent.cue'
    cue.write_text('FILE "silent.bin" BINARY\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n')
    results['cdda-info'] = json.loads(run([str(runtime / 'qemu-img.exe'), 'info', '-f',
                                         'cdda', '--output=json', str(cue)]))
    assert results['cdda-info']['format'] == 'cdda'
    (fixture / 'disk.vhd').write_bytes(bytes(512))
    env.update(CDDA_DISK=str(fixture / 'disk.vhd'), CDDA_IMAGE=str(cue),
               NV31_VBIOS=str(runtime / 'pc-bios/vgabios.bin'))
    for name in ['Run-CDDA-Test.cmd', 'Run-CDDA-HDA.cmd']:
        results[name] = run([os.environ['COMSPEC'], '/d', '/c', str(pkg / name), '--check'])
    assert not (pkg / 'nvram.bin').exists(), '--check must not create files'
    for label, vk, worker, audio, accel, display in [
        ('cpu-ac97', 'off', 'off', 'ac97', 'tcg', 'none'),
        ('vulkan-ac97-sdl', 'on', 'off', 'ac97', 'tcg', 'sdl,gl=off'),
        ('vulkan-thread-hda-sdl', 'on', 'on', 'hda', 'whpx', 'sdl,gl=off')]:
        with socket.socket() as reserved:
            reserved.bind(('127.0.0.1', 0))
            port = reserved.getsockname()[1]
        command = [exe, '-machine', 'kt600,mc97=off,printer=off,x-via-fixed-irq-routing=on',
                   '-accel', accel, '-m', '64', '-S', '-nodefaults', '-vga', 'none',
                   '-device', f'nv31-vga,id=nv31,addr=3,vulkan={vk},x-render-thread={worker}',
                   '-L', str(runtime / 'pc-bios'), '-bios', str(runtime / 'bios.bin'),
                   '-display', display, '-audio', 'sdl', '-monitor', 'none',
                   '-qmp', f'tcp:127.0.0.1:{port},server=on,wait=off']
        if audio == 'hda':
            command += ['-global', 'vt8237-isa.x-ac97-enabled=off', '-device',
                        'intel-hda,id=ich6,addr=2', '-device', 'hda-output,bus=ich6.0']
        process = subprocess.Popen(command, cwd=pkg, env=env, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, text=True)
        replies = {}
        try:
            deadline = time.monotonic() + 30
            while True:
                try:
                    connection = socket.create_connection(('127.0.0.1', port), 1)
                    break
                except OSError:
                    if process.poll() is not None or time.monotonic() > deadline:
                        raise RuntimeError(process.communicate(timeout=5))
                    time.sleep(.05)
            with connection:
                connection.settimeout(30)
                stream = connection.makefile('rb')
                assert 'QMP' in json.loads(stream.readline())
                commands = [
                    {'execute': 'qmp_capabilities', 'id': 'cap'},
                    {'execute': 'qom-get', 'arguments': {'path': '/machine/peripheral/nv31',
                                                       'property': 'x-renderer'}, 'id': 'renderer'},
                    {'execute': 'query-pci', 'id': 'pci'},
                    {'execute': 'quit', 'id': 'quit'}]
                for request in commands:
                    connection.sendall((json.dumps(request) + '\n').encode())
                    while True:
                        response = json.loads(stream.readline())
                        assert 'error' not in response, response
                        if response.get('id') == request['id']:
                            replies[request['id']] = response['return']
                            break
            stdout, stderr = process.communicate(timeout=15)
            assert process.returncode == 0, stderr
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)
        ids = [(d['id']['vendor'], d['id']['device']) for bus in replies['pci'] for d in bus['devices']]
        assert (0x10de, 0x0312) in ids, ids
        if audio == 'hda':
            assert (0x8086, 0x2668) in ids and (0x1106, 0x3059) not in ids, ids
        else:
            assert (0x1106, 0x3059) in ids, ids
        if vk == 'on':
            assert 'Vulkan' in replies['renderer'], replies['renderer']
        results[label] = {'renderer': replies['renderer'], 'audio': audio,
                          'accelerator': accel, 'stderr': stderr}
    source_zip = assets / 'qemu-kt600-cdda-audio-source.zip'
    with zipfile.ZipFile(source_zip) as archive:
        assert archive.testzip() is None
        assert any(n.endswith('/tests/qtest/via-ac97-test.c') for n in archive.namelist())
    patch = assets / 'qemu-kt600-cdda-audio.patch'
    assert not re.search(r'\b[A-Z0-9]{5}(?:-[A-Z0-9]{5}){4}\b', patch.read_text(encoding='utf-8'))
    git_env = os.environ.copy()
    git_env['GIT_INDEX_FILE'] = str(root / 'verify.index')

    def git(*options):
        return subprocess.check_output(['git', '-C', str(args.source), *options], env=git_env).decode().strip()

    git('read-tree', 'f210851c08')
    git('apply', '--cached', '--whitespace=nowarn', str(patch))
    actual = git('write-tree')
    expected = (pkg / 'source/source-tree.txt').read_text().strip()
    assert actual == expected, (actual, expected)
    results['source_tree'] = actual
    results['patch'] = 'Applies to f210851c08 and reconstructs the exact source tree'
    results['manifest'] = 'All packaged file SHA256 values matched'
    results['archives'] = 'ZIP integrity verified; no guest disk, music or proprietary ROM bundled'
    results['regressions'] = {'ide': 21, 'via-ac97': 5, 'intel-hda': 4,
                              'nv31-cpu': 22, 'nv31-thread': 22, 'ahci': 1, 'total': 75}
    for name, count in results['regressions'].items():
        if name == 'total':
            continue
        log = (pkg / 'validation' / (name + '.log')).read_text()
        assert len(re.findall(r'^ok \d+ ', log, re.MULTILINE)) == count
        assert not re.search(r'^not ok ', log, re.MULTILINE)
    (assets / 'package-validation.json').write_text(json.dumps(results, indent=2) + '\n')
    sums = [f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}'
            for p in sorted(assets.iterdir()) if p.is_file() and p.name != 'SHA256SUMS.txt']
    (assets / 'SHA256SUMS.txt').write_text('\n'.join(sums) + '\n')
    print(json.dumps(results, indent=2))


if __name__ == '__main__':
    main()
