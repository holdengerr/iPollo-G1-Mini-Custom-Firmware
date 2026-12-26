"""Exercise startup against redirected controller functions only. Run with Python 3 on Linux."""
from pathlib import Path
import subprocess as sp
import tempfile

here = Path(__file__).resolve().parent
root = here.parent
native = here if (here/"custom-mcu-loader.c").exists() else root/"src/miner/native"
init = here if (here/"custom-miner.init").exists() else root/"src/openwrt/init"
src = (native/"custom-mcu-loader.c").read_text()
script = (init/"custom-miner.init").read_text()
if not __debug__:
    raise SystemExit("tests require assertions")

def stub(signature, body):
    global src
    start = src.index("{", src.rindex(signature))
    end = src.index("\n}", start)
    src = src[:start+1]+"\n"+body+src[end:]

src = src.replace("static int verbose", "static int opened, loaded; static int verbose")
stub("static int mcu_open_bus(", """
  printf("open=%d\\n",bus);
  if (++opened==1 && bus==0 && getenv("SECOND")) return -1;
  m->fd=100+bus; m->bus=bus; return 0;""")
stub("static void mcu_close(", "  m->fd=-1;")
stub("static void stock_gpio_probe_prep(", "  return;")
stub("static int led_reset_pulse(", '  puts("reset"); return 0;')
stub("static int mcu_write(", "  return 0;")
stub("static int load_mcu(", '  puts("load"); loaded=1; return 0;')
stub("static int mcu_read(", """
  if (m->fd!=100+m->bus) abort();
  if (reg==0x4f000230U) { *value=0xaaaaaaaaU; return 0; }
  if (reg<REG_APP_CODE_CRC || reg>REG_LOADER_DATA_CRC) return -1;
  unsigned i=(reg-REG_APP_CODE_CRC)/4;
  if (i==3 && getenv("INCOMPLETE")) return -1;
  const uint32_t words[]={2,1,3,4};
  *value=fw_crc_words((unsigned char *)&words[i],1);
  if (getenv("RETAINED")) *value=0xb33ec6c6U;
  if (i==3 && loaded && getenv("DRIFT")) *value^=1;
  return 0;""")
assert "/dev/i2c-" not in src
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    (d/"test.c").write_text(src)
    for name,layout,values in [("Mini-G22",[4,8,0,4],[1,2]),
                               ("Mini-G22-Loader",[0,4,4,8],[3,4])]:
        (d/(name+".bin")).write_bytes(b"".join(x.to_bytes(4,"little") for x in values))
        (d/(name+".txt")).write_text("\n".join(map(str,layout))+"\n")
    sp.run(["gcc","-Wall","-Wextra","-Werror","-fsyntax-only",native/"custom-mcu-loader.c"],check=True)
    sp.run(["gcc","test.c","-o","test"],cwd=d,check=True)
    def run(args,rc,marker="",**env):
        r=sp.run(["./test","--firmware-dir",tmp,*args.split()],cwd=d,env=env,
                 capture_output=True,text=True)
        assert r.returncode==rc and marker in r.stdout,(r,args)
        if "--load" not in args or rc==2:
            assert "reset" not in r.stdout and "load\n" not in r.stdout
        return r.stdout
    run("--require-match --status --bus 2",0,"bus=2 checksum=match")
    run("--status",0,"checksum=mismatch",RETAINED="1")
    run("--status --require-match",1,"checksum=mismatch",RETAINED="1")
    run("--status",1,"checksum=incomplete",INCOMPLETE="1")
    run("--require-match --status",1,"checksum=incomplete",INCOMPLETE="1")
    for args in ("--load --status","--status --load","--bus xyz","--bus 2 --bus 1"):
        assert "open=" not in run(args,2)
    for env,rc,marker in [({},0,"match"),({"DRIFT":"1"},1,"mismatch"),
                          ({"INCOMPLETE":"1"},1,"incomplete")]:
        out=run("--require-match --load --force-load",rc,"bus=1 checksum="+marker,SECOND="1",**env)
        assert out.count("open=")==2 and out.splitlines().count("reset")==out.splitlines().count("load")==1,out
    sp.run(["sh","-n",init/"custom-miner.init"],check=True)
    fn=script[script.index("mcu_init() {"):].split("\n}",1)[0]+"\n}"
    fn=fn.replace("/usr/bin/custom-mcu-loader","./mock").replace("/tmp/g1m-mcu-loader","./log")
    (d/"mock").write_text('#!/bin/sh\necho "$*" >> calls\nexit 1\n')
    (d/"mock").chmod(0o700)
    for enabled in (0,1):
        r=sp.run(["sh","-c",fn+"\nmcu_init"],cwd=d,capture_output=True,
                 env=dict(CUSTOM_MCU_INIT=str(enabled),CUSTOM_MCU_LOADER_ARGS="--load --bus 2",
                          MCU_DIAG_LOG="diag"))
        assert r.returncode==enabled
    assert (d/"calls").read_text()=="--require-match --load --bus 2\n"
    print("PASS strict checks, diagnostic mismatch, incomplete reads, bus retention and init exit")
