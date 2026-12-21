"""Linux or Windows with WSL. Optional RV32I cross-check under QEMU."""
import argparse
import binascii
import os
from pathlib import Path
import struct
import subprocess
import tempfile


def run(*args):
    return subprocess.check_output(args, timeout=30)


def verify(data):
    if len(data)!=5*48:
        raise ValueError("frame count")
    for i,(gen,reason) in enumerate([(0,0),(0,1),(1,2),(1,3),(1,1)]):
        row=data[i*48:i*48+48]
        hdr=struct.unpack_from(">HIII",row)
        if (hdr!=(0xd578,0x12345601,gen,i+1) or row[43]!=reason or
            binascii.crc_hqx(row[:-2],0)!=int.from_bytes(row[-2:],"big")):
            raise ValueError("frame %d" % i)


def main(rvcc):
    linux=["wsl.exe","--exec"] if os.name=="nt" else []
    flags=["-std=c11","-Wall","-Wextra","-Werror"]
    os.chdir(Path(__file__).resolve().parent)
    with tempfile.TemporaryDirectory(dir=".") as d:
        exe=Path(d).name+"/trial"
        for case,src in [("observer",["observer.c"]),("compact",["compact.c","observer.c"])]:
            src.append("test_"+case+".c")
            oracle=None
            for opt in ["-O0","-O2"]:
                run(*linux,"cc",*flags,opt,"-no-pie","-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all",*src,"-o",exe)
                result=run(*linux,exe)
                if case=="compact":
                    verify(result)
                if oracle is not None and result!=oracle:
                    raise ValueError("native mismatch")
                oracle=result
            print(case,"native ASan+UBSan O0/O2 passed")
            if rvcc:
                run(rvcc,*flags,"-Os","-ffreestanding","-fno-builtin","-nostdlib","-static",
                    "-mno-relax","-march=rv32i","-mabi=ilp32","-Wl,-e,_start,--no-relax,--build-id=none",
                    "-DCL_TX_ONLY" if case=="compact" else "-DRV_MODEL",*src,"-o",exe+".elf")
                if run(*linux,"qemu-riscv32",exe+".elf")!=oracle:
                    raise ValueError("RV32I mismatch")
                print(case,"RV32I QEMU passed")


if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--rvcc",help="optional RV32I-capable GCC executable")
    main(p.parse_args().rvcc)
