"""Source-only, guarded review build. Never contacts a device."""
import sys, os, shutil, tempfile, subprocess, runpy, hashlib, json
from pathlib import Path
src=Path(__file__).resolve().parent
def verify(data,pin):
    got=hashlib.sha256(data).hexdigest()
    if got!=pin:raise ValueError((got,pin))
    print('verified',got)
def build(root,mode,dest):
    shutil.copytree(src,root)
    base=root/'outputs/mining-arm-link-v1'
    stage=root/'outputs/parallel-engineering/asic-engine/g22_first_staged_v1'
    frozen=stage/'build'
    frozen.mkdir()
    env=os.environ.copy()
    env['G1M_CUSTOM_FIRMWARE_ROOT']=str(root/'g1m-custom-firmware')
    env['G22_BOOT_ADAPTERS']=str(base/'perf-engine/build')
    if mode=='g22':
        cfg=runpy.run_path(str(stage/'build.py'))
        code=cfg['compile_image'](frozen,'loader',0x1000)
        verify(code,'15c2a5f4f50d4ef925e8cd39dfbc94a1510406ebec1414a7b624e07c134a39f8')
        blob=code.ljust(0x1e000,b'\0')+cfg['LOADER_DATA']
        verify(blob,'cc592d594061067830872078cd8e3854a04c113af011fb104b6b01ec7bd6a866')
        (frozen/'Mini-G22-Loader.bin').write_bytes(blob)
        subprocess.run([sys.executable,'-B','mining-g22/build_review.py',root/'review'],cwd=base,env=env,check=True)
        out=root/'review'
        assert json.loads((out/'review.json').read_text())['deployable'] is False
        verify((out/'pair.review').read_bytes(),'9ab81f91c660e4c86ca27e9ea8cd91dc6b5bdde7229eb7becd3a4ce9bcecb0bc')
        verify((out/'mining.review.elf').read_bytes(),'50badcf623584a11ba2c7d0b8cc38a817293e54b965a4773f2af9ba844f6c97d')
        shutil.copytree(out,dest)
        shutil.copyfile(frozen/'Mini-G22-Loader.bin',dest/'base.review')
    elif mode=='arm':
        ref=Path(sys.argv[3]).resolve()
        blob=(ref/'base.review').read_bytes()
        verify(blob,'cc592d594061067830872078cd8e3854a04c113af011fb104b6b01ec7bd6a866')
        (frozen/'Mini-G22-Loader.bin').write_bytes(blob)
        cc=Path(os.environ['CC']).resolve(strict=True)
        assert cc.name=='arm-none-linux-gnueabihf-gcc'
        target=base/'standby-v1/runtime_build.py'
        text=target.read_text()
        old=next(line for line in text.splitlines() if line.startswith('arm='))
        target.write_text(text.replace(old,'arm=Path('+repr(str(cc))+')'))
        target=base/'standby-v1/loader_parts.py'
        data=(root/'g1m-custom-firmware/loader-source.c').read_bytes()
        assert hashlib.sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()=='cfa1e5053aff918b12fb095ecf1792f71d83794e'
        target.write_text(target.read_text().replace('from admin import FIRMWARE','from pathlib import Path').replace('subprocess.check_output(["git","-C",str(FIRMWARE),"cat-file","blob",BLOB])','(Path(__file__).resolve().parents[3]/"g1m-custom-firmware/loader-source.c").read_bytes()'))
        exe=root/'g1-final'
        subprocess.run([sys.executable,'-B','mining-link/link.py',root/'arm.o',exe,ref/'pair.review'],cwd=base,env=env,check=True)
        verify(exe.read_bytes(),'551ff2f8d993b0b44e26d75e6556c1e1e8b4a709597379f5024dfd59a7b0738d')
        subprocess.run(['sh','mining-web/build.sh',root/'overlay'],cwd=base,env=env,check=True)
        shutil.copytree(root/'overlay',dest/'overlay')
        shutil.copyfile(exe,dest/'arm.review')
    else: raise ValueError('expected g22 or arm')
if __name__=='__main__':
    if not __debug__ or len(sys.argv) not in (3,4):raise SystemExit('use g22 NEW or arm NEW G22_BUILD with assertions enabled')
    dest=Path(sys.argv[2]).resolve()
    if dest.exists() or src in dest.parents:raise ValueError('require unused destination outside source')
    with tempfile.TemporaryDirectory() as tmp:build(Path(tmp)/'src',sys.argv[1],dest)
