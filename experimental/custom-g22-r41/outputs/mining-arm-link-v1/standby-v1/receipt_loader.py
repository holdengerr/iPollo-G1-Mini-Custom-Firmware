"""Build a private loader copy and verify its pre-A4 publication."""
from pathlib import Path
from hashlib import sha256
import runpy
import shutil

base=Path(__file__).resolve().parents[1]/"asic-engine/g22_first_staged_v1"

def linked(work,app):
    tools=runpy.run_path(str(base/"build.py"))
    compile_image=tools["compile_image"]
    assert compile_image(work,"loader",0x1000)==(base/"build/loader.code").read_bytes()
    for name in ("entry.S","entry.ld"):
        shutil.copyfile(base/name,work/name)
    src=(base/"loader.c").read_text()
    assert 0<len(app)<=0xf000 and len(app)%4==0
    # Pin both lengths to the actual linked spans. The original upper bounds
    # still apply, but a plausible short count must never admit the app.
    with (work/"entry.ld").open("a") as script:
        script.write("\nloader_words = SIZEOF(.text) / 4;\n")
    counts=src.index("    uint32_t app_code = read_word(")
    src=src[:counts]+"""
    write_word(0x4304u,0);
    __asm__ volatile("fence iorw, iorw" ::: "memory");
    extern const unsigned char loader_words[];
"""+src[counts:]
    begin=src.index("    write_word(0x4f000200u")
    end=src.index("    write_word(0x4f000004u",begin)
    # NOLOAD state until engine_init. Leave the app latch at 0x4300 alone.
    crc=tools["COMMON"]["crc_loaded_words"]
    src=src[:begin]+f"""
    if (app_code != {len(app)//4}u || loader_code != (uintptr_t)loader_words) return 0;
    uint32_t id=read_word(0x3000u);
    if ((id>>24)!=0xa5 || !(id&0xffffffu)) return 0;
    uint32_t a=checksum(0x10000u,app_code);
    if (a != {crc(app):#x}u) return 0;
    uint32_t b=checksum(0x3000u,app_data);
    uint32_t c=checksum(0x1000u,loader_code);
    uint32_t d=checksum(0x1f000u,loader_data);
    write_word(0x4f000200u,a);
    write_word(0x4f000204u,b);
    write_word(0x4f000208u,c);
    write_word(0x4f00020cu,d);
    write_word(0x4308u,a);
    write_word(0x430cu,b);
    write_word(0x4310u,c);
    write_word(0x4314u,d);
    __asm__ volatile("fence iorw, iorw" ::: "memory");
    if (read_word(0x3000u)!=id) return 0;
    write_word(0x4304u,id);
    __asm__ volatile("fence iorw, iorw" ::: "memory");
"""+src[end:]
    (work/"loader.c").write_text(src)
    compile_image.__globals__["HERE"]=work
    loader=compile_image(work,"loader",0x1000)
    assert 0<len(loader)<=0x2000 and len(loader)%4==0
    print("receipt loader",len(loader),sha256(loader).hexdigest(),flush=True)
    for offset,value in ((0,0xb33ec6c6),(0,len(app)//4-1),(8,len(loader)//4-1),
                         (4,0),(12,2)):
        m=tools["CoreReplay"](app,loader,"complete")
        m.host[tools["G22_COUNT"]+offset]=value
        m.spans[0x3000]=(0xa5000001).to_bytes(4,"little")
        while m.pc!=0x10000 and m.step_count<500000:
            pc=m.pc
            m.step()
            if pc==m.pc: break
        assert m.pc==pc and m.pc!=0x10000
        assert m.writes==tools["MCU_SETUP"]+[(0x4304,0),(tools["SLOT"],0x674c1104)]
    print("five invalid count cases parked with receipt invalidated",flush=True)
    for session,damaged in ((0x41b019e2,False),(0xa5000001,True),(0xa5000001,False)):
        m=tools["CoreReplay"](app,loader,"complete")
        if damaged:
            m.spans[0x10000]=app[:-1]+bytes([app[-1]^1])
        m.spans[0x3000]=session.to_bytes(4,"little")
        while m.pc!=0x10000 and m.step_count<5_000_000:
            pc=m.pc
            m.step()
            if pc==m.pc: break
        expected=tools["MCU_SETUP"]+[(0x4304,0)]
        if session==0x41b019e2 or damaged:
            assert m.pc==pc and m.pc!=0x10000 and m.writes==expected+[(tools["SLOT"],0x674c1104)]
            if damaged: print("damaged final application word rejected before transfer",flush=True)
            continue
        sums=[crc(m.spans[a]) for a in (0x10000,0x3000,0x1000,0x1f000)]
        for address in (0x4f000200,0x4308):
            expected.extend((address+i*4,v) for i,v in enumerate(sums))
        expected.extend([(0x4304,session),(0x4f000004,0x10e00)])
        assert m.pc==0x10000 and m.writes==expected
        print("simulated receipt",*[hex(v) for v in sums],flush=True)
    return loader
