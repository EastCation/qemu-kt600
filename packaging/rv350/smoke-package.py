"""Verify archive contents, dependency isolation and TCG/WHPX renderer init."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import socket
import subprocess
import time
import zipfile


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream,'sha256').hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    out=args.output.resolve()
    assets=out/'assets'
    with zipfile.ZipFile(assets/'KT600-RV350-win64.zip') as z:
        assert z.testzip() is None
        assert not any(n.lower().endswith(('.vhd','.qcow2','.iso','.rom','.wav','.mp4','.img')) for n in z.namelist())
        z.extractall(out/'extracted')
    pkg=out/'extracted/KT600-RV350-win64'
    runtime=pkg/'runtime'
    for row in (pkg/'manifest-sha256.txt').read_text().splitlines():
        expected,name=row.split('  ',1)
        assert sha(pkg/name)==expected,name
    env=dict(os.environ)
    system=Path(os.environ['SystemRoot'])
    env.update(PATH=str(runtime)+';'+str(system/'System32')+';'+str(system),
               TEMP=str(out),TMP=str(out),SDL_RENDER_DRIVER='software')
    def run(cmd):
        p=subprocess.run(cmd,cwd=pkg,env=env,capture_output=True,text=True,timeout=45)
        assert p.returncode==0,(cmd,p.returncode,p.stdout,p.stderr)
        return p.stdout
    exe=str(runtime/'qemu-system-x86_64.exe')
    result={'qemu':run([exe,'--version']),
            'qemu-img':run([str(runtime/'qemu-img.exe'),'--version'])}
    assert (runtime/'SDL2.dll').is_file() and (runtime/'SDL3.dll').is_file()
    fixture=out/'check-fixture'
    fixture.mkdir(exist_ok=True)
    (fixture/'base.vhd').write_bytes(bytes(512))
    env.update(RV350_BASE=str(fixture/'base.vhd'),RV350_VBIOS=str(runtime/'pc-bios/vgabios.bin'))
    for name in ('Run-RV350.cmd','Run-Vista.cmd','Run-Win7.cmd','Run-Longhorn5219.cmd'):
        result[name]=run([os.environ['COMSPEC'],'/d','/c',str(pkg/name),'--check'])
        assert 'Writable disk:' in result[name]
        assert ('tcg' if 'Longhorn' in name else 'whpx') in result[name]
    env.update(RV350_DISK=str(fixture/'base.vhd'),RV350_DISK_FORMAT='raw',
               RV350_ACCEL='tcg',RV350_RENDERER='off')
    result['launcher-overrides']=run([os.environ['COMSPEC'],'/d','/c',
                                     str(pkg/'Run-Win7.cmd'),'--check'])
    assert '/ tcg /' in result['launcher-overrides'] and 'Vulkan: off' in result['launcher-overrides']
    for key in ('RV350_DISK','RV350_DISK_FORMAT','RV350_ACCEL','RV350_RENDERER'):
        env.pop(key)
    assert not (pkg/'data').exists(),'--check must not create persistent data'
    for accel,renderer_mode,device in (('tcg','off',0),('tcg','on',0),
                                      ('tcg','on',1),('whpx','on',0),('whpx','on',1)):
        with socket.socket() as reserve:
            reserve.bind(('127.0.0.1',0))
            port=reserve.getsockname()[1]
        cmd=[exe,'-machine','kt600,mc97=off,printer=off,x-via-fixed-irq-routing=on,vmport=off',
             '-accel',accel,'-cpu','athlon-xp' if accel=='tcg' else 'host,vmware-cpuid-freq=off',
             '-m','64M','-S','-nodefaults','-vga','none',
             '-L',str(runtime/'pc-bios'),'-bios',str(runtime/'bios.bin'),
             '-global','kt600-host.agp=on','-device','kt600-agp-bridge,id=agp,addr=01.0',
             '-device',f'rv350-vga,id=rv350,bus=agp,addr=00.0,agp=on,romfile=,vulkan={renderer_mode},vulkan-device={device}',
             '-netdev','user,id=rv350-net','-device',f'{"rtl8139" if device == 0 else "e1000"},id=rv350-nic,netdev=rv350-net,bus=pci.0,addr=0b.0,romfile=',
             '-usb','-device','usb-mouse','-display','sdl,gl=off','-audio','none',
             '-monitor','none','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
        proc=subprocess.Popen(cmd,cwd=pkg,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        try:
            deadline=time.monotonic()+30
            while True:
                try:
                    sock=socket.create_connection(('127.0.0.1',port),1)
                    break
                except OSError:
                    if proc.poll() is not None or time.monotonic()>deadline:
                        raise RuntimeError(proc.communicate(timeout=2))
                    time.sleep(.05)
            with sock:
                sock.settimeout(30)
                stream=sock.makefile('rb')
                assert 'QMP' in json.loads(stream.readline())
                def q(cmd,**arguments):
                    sock.sendall((json.dumps(dict(execute=cmd,arguments=arguments))+'\n').encode())
                    while True:
                        r=json.loads(stream.readline())
                        assert 'error' not in r,r
                        if 'return' in r:
                            return r['return']
                q('qmp_capabilities')
                renderer=q('qom-get',path='/machine/peripheral/rv350',property='x-renderer')
                assert renderer.startswith('Vulkan:') if renderer_mode=='on' else renderer=='CPU',renderer
                pci=q('query-pci')
                def ids(buses):
                    result=[]
                    for bus in buses:
                        for d in bus.get('devices',[]):
                            result.append((d['id']['vendor'],d['id']['device']))
                            if 'pci_bridge' in d:
                                result.extend(ids([d['pci_bridge']]))
                    return result
                found=ids(pci)
                assert (0x1106,0xb198) in found,found
                # Before firmware assigns secondary bus numbers, query-pci
                # may omit child devices. Check realization through QOM too.
                assert q('qom-get',path='/machine/peripheral/rv350',property='realized')
                assert q('qom-get',path='/machine/peripheral/rv350',property='agp')
                qtree=q('human-monitor-command',**{'command-line':'info qtree'})
                assert 'dev: rv350-vga' in qtree and 'bus: agp' in qtree,qtree
                q('quit')
            stdout,stderr=proc.communicate(timeout=15)
            assert proc.returncode==0,stderr
            result[f'{accel}-{renderer_mode}-{device}']=dict(renderer=renderer,pci=found,agp_gpu_realized=True,stderr=stderr.decode(errors='replace'))
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=5)
    with zipfile.ZipFile(assets/'qemu-kt600-rv350-source.zip') as z:
        assert z.testzip() is None
        assert 'qemu-kt600-rv350/target/i386/emulate/x86_emu.c' in z.namelist()
        assert 'qemu-kt600-rv350/tests/qtest/whpx-mmio-push.asm' in z.namelist()
        assert 'CLEAR_ZMASK' in z.read('qemu-kt600-rv350/hw/display/rv350_3d.c').decode()
    import re
    for doc in (pkg/'README-RV350.zh-CN.md',pkg/'docs/README-RV350.zh-CN.md',
                pkg/'docs/rv350-release.zh-CN.md'):
        for target in re.findall(r'!?\[[^\]]*\]\(([^)]+)\)',doc.read_text(encoding='utf-8')):
            if not target.startswith(('https://','http://')):
                assert (doc.parent/target).is_file(),(doc,target)
    result.update(manifest='Every packaged SHA256 matched',archives='ZIP CRCs passed; no OS disk or proprietary ROM',
                  source_tree=(pkg/'source/source-tree.txt').read_text().strip())
    (assets/'package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    sums=[f'{sha(p)}  {p.name}' for p in sorted(assets.iterdir()) if p.is_file() and p.name!='SHA256SUMS.txt']
    (assets/'SHA256SUMS.txt').write_text('\n'.join(sums)+'\n')
    print(json.dumps(result,indent=2))


if __name__=='__main__':
    main()
