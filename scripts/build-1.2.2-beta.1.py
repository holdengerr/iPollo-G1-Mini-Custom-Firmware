import gzip,hashlib,os,stat,subprocess as sp,tarfile,tempfile,json
from pathlib import Path
import sys
here=Path(__file__).resolve().parents[1]
v='1.2.2-beta.1'
out=here/'dist'/v
out.mkdir(exist_ok=True,parents=True)
img=Path(sys.argv[1]).resolve()
assert hashlib.sha256(img.read_bytes()).hexdigest()=='4a7e82f30660e255e45efbdf7839ebd8d288c65cd8b2329860dfa720c4a5e23f'
base=out/'base.squashfs'
base.write_bytes(img.read_bytes()[36864*512:])
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
assert sha(base)=='8551ae0884608e5ab1338b986b5412927417a1368d45fe6ccabcb8ddbad6ca46'
assert sha(img)=='4a7e82f30660e255e45efbdf7839ebd8d288c65cd8b2329860dfa720c4a5e23f'

def tree(t):
    return {str(p.relative_to(t)):(stat.S_IMODE(p.lstat().st_mode),os.readlink(p) if p.is_symlink() else sha(p) if p.is_file() else 'dir') for p in t.rglob('*')}
def unpack(p,t): sp.run(['unsquashfs','-no-progress','-processors','2','-d',t,p],check=True,stdout=sp.DEVNULL)
with tempfile.TemporaryDirectory() as temp:
    t=Path(temp)/'original'
    unpack(base,t)
    before=tree(t)
    changed={'etc/init.d/custom-miner','usr/bin/custom-grin-miner.lua'}
    (t/'etc/init.d/custom-miner').write_bytes((here/'src/openwrt/init/custom-miner.init').read_bytes().replace(b'\r\n',b'\n'))
    # Match the six CRLF blank lines retained by the 1.2.1 packaging process.
    lua=(here/'src/miner/custom-grin-miner.lua').read_bytes().replace(b'\r\n',b'\n')
    assert lua.endswith(b'\n'*7)
    (t/'usr/bin/custom-grin-miner.lua').write_bytes(lua[:-6]+b'\r\n'*6)
    for n in ['etc/g1m-version','etc/rc.local','etc/g1m-release.json','www/custom-miner-profile.json']:
        p=t/n
        s=p.read_text().replace('1.2.1',v)
        if n.endswith('release.json'):
            data=json.loads(s)
            data.update(build_date_utc='2026-12-12T20:50:00Z',git_commit='c9fa91c',base_commit='907462c')
            s=json.dumps(data,indent=2)+'\n'
        p.write_text(s)
        changed.add(n)
    after=tree(t)
    assert {k for k in before if after[k]!=before[k]}==changed
    sq=out/f'G1M-{v}-rootfs.squashfs'
    sp.run(['mksquashfs',t,sq,'-noappend','-processors','2','-comp','xz','-b','262144','-all-root','-no-progress','-all-time','1797108600','-mkfs-time','1797108600'],check=True,stdout=sp.DEVNULL)
    assert sq.stat().st_size<=0xbf0000
    check=Path(temp)/'check'
    unpack(sq,check)
    assert tree(check)==after
    for name in ['etc/init.d/custom-miner','etc/rc.local','usr/bin/g1m-support-bundle']:
        sp.run(['qemu-arm','-L',check,check/'bin/busybox','sh','-n',check/name],check=True)
    sp.run(['qemu-arm','-L',check,check/'usr/bin/lua','-e','assert(loadfile("usr/bin/custom-grin-miner.lua"))'],cwd=check,check=True)
    assert after['root/Mini-G22.bin']==after['root/profiles/Mini-G22-stable-1872-v1080.bin']
    pins={n:after[n][1] for n in sorted(after) if n in changed or n.startswith(('root/Mini-G22','root/profiles/Mini-G22'))}
    print(json.dumps(pins,indent=2))
    (out/'pins.json').write_text(json.dumps(pins,indent=2)+'\n')
    offset=36864*512
    assert img.read_bytes()[offset:]==base.read_bytes()
    new=out/f'G1M-{v}.img'
    new.write_bytes(img.read_bytes()[:offset]+sq.read_bytes())
    gz=out/f'{new.name}.gz'
    gz.write_bytes(gzip.compress(new.read_bytes(),compresslevel=9,mtime=0))
    assert gzip.decompress(gz.read_bytes())==new.read_bytes()
    (out/'checksums.txt').write_text(''.join(f'{sha(p)}  {p.name}\n' for p in [sq,new,gz]))
    print(len(after), 'entries verified',sq.stat().st_size,sha(gz))
