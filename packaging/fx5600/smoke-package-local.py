import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import socket
import time
import zipfile

root = Path('F:/Temp/opencode/kt600-fx5600-release')
assets = root/'assets'
out = root/'extracted'
with zipfile.ZipFile(assets/'KT600-FX5600-Experimental-win64.zip') as z:
    assert z.testzip() is None
    names = z.namelist()
    assert not any(name.lower().endswith(('.vhd','.qcow2','.iso','.mp4','.rom')) for name in names)
    z.extractall(out)
pkg = out/'KT600-FX5600-Experimental-win64'
assert (pkg/'SDL2.dll').is_file()
assert (pkg/'SDL3.dll').is_file()
env = os.environ.copy()
env['PATH'] = str(pkg)+';'+os.environ['SystemRoot']+'/System32;'+os.environ['SystemRoot']
exe = str(pkg/'qemu-system-x86_64.exe')
def run(args, **kwargs):
    result = subprocess.run(args, cwd=pkg, env=env, capture_output=True,
                            text=True, timeout=45, **kwargs)
    if result.returncode:
        raise RuntimeError(f'Exit {result.returncode}: {result.stderr}\n{result.stdout}')
    return result
results = {}
results['version'] = run([exe,'--version']).stdout
results['qemu-img'] = run([str(pkg/'qemu-img.exe'),'--version']).stdout
for label, backend, display in [('cpu','off','none'), ('vulkan','on','none'),
                                ('sdl-vulkan','on','sdl,gl=off')]:
    commands = [
        {'execute':'qmp_capabilities', 'id':'cap'},
        {'execute':'qom-get', 'arguments':{'path':'/machine/peripheral/nv31','property':'x-renderer'}, 'id':'renderer'},
        {'execute':'quit','id':'quit'},
    ]
    with socket.socket() as reserved:
        reserved.bind(('127.0.0.1',0))
        port = reserved.getsockname()[1]
    process = subprocess.Popen([exe,'-machine','kt600,mc97=off,printer=off,x-via-fixed-irq-routing=on',
        '-accel','tcg','-m','64','-S','-nodefaults','-vga','none',
        '-device',f'nv31-vga,id=nv31,addr=3,vulkan={backend}',
        '-L',str(pkg/'pc-bios'),'-bios',str(pkg/'firmware/bios.bin'),
        '-display',display,'-audio','none','-monitor','none','-qmp',
        f'tcp:127.0.0.1:{port},server=on,wait=off'],
        cwd=pkg,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    responses = []
    try:
        deadline = time.monotonic()+30
        while True:
            try:
                connection = socket.create_connection(('127.0.0.1',port),1)
                break
            except OSError:
                if process.poll() is not None or time.monotonic()>deadline:
                    raise RuntimeError(process.communicate(timeout=5))
                time.sleep(.05)
        with connection:
            connection.settimeout(30)
            stream = connection.makefile('rb')
            responses.append(json.loads(stream.readline()))
            for command in commands:
                connection.sendall((json.dumps(command)+'\n').encode())
                while True:
                    response = json.loads(stream.readline())
                    responses.append(response)
                    if response.get('id') == command['id']:
                        break
        stdout, stderr = process.communicate(timeout=15)
        assert process.returncode == 0, stderr
    finally:
        if process.poll() is None:
            process.terminate()
            process.wait(timeout=5)
    assert not any('error' in response for response in responses), responses
    renderer = next(r['return'] for r in responses if r.get('id') == 'renderer')
    if backend == 'on':
        assert 'Vulkan' in renderer, renderer
    results[label] = {'renderer':renderer, 'stderr':stderr}
for line in (pkg/'manifest-sha256.txt').read_text().splitlines():
    expected, name = line.split('  ',1)
    assert hashlib.sha256((pkg/name).read_bytes()).hexdigest() == expected, name
for name in ['qemu-fx5600-source.zip']:
    with zipfile.ZipFile(assets/name) as z:
        assert z.testzip() is None
        assert any(n.endswith('/hw/display/nv31_fifo.c') for n in z.namelist())
patch = (assets/'qemu-fx5600-experimental.patch').read_text(encoding='utf-8',errors='replace')
key_pattern = re.compile(r'\b[A-Z0-9]{5}(?:-[A-Z0-9]{5}){4}\b')
assert not key_pattern.search(patch), 'Possible product key in source patch; review required'
results['manifest'] = 'All files matched'
results['archives'] = 'ZIP integrity verified; no guest disks, ISOs, videos or proprietary VBIOS'
results['patch'] = 'No product-key pattern detected'
(root/'package-validation.json').write_text(json.dumps(results,indent=2)+'\n')
print(json.dumps(results,indent=2))
