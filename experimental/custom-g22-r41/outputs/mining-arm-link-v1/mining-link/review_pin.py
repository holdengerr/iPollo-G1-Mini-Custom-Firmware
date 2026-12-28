"""Exact review pair for the guarded mining build. Never change legacy pins."""
from hashlib import sha256
from pathlib import Path

def emit(root, reference):
    data = reference.read_bytes()
    code, loader = data[:29216], data[29216:]
    if (len(code)!=29216 or len(loader)!=704 or
        sha256(code).hexdigest()!="6bef2ca61bfcf2b0149dabd54bd9e4d2681bb14774013bb3abf19b7d0665b499" or
        sha256(loader).hexdigest()!="a9a3d10dac12333a602d492322e834df614db8fdf164eaf98c14e48d7903f8fc"):
        raise ValueError("unexpected G22 review pair")
    base=Path(__file__).resolve().parents[2]/"parallel-engineering/asic-engine/g22_first_staged_v1/build"
    frozen=(base/"Mini-G22-Loader.bin").read_bytes()
    if sha256(frozen).hexdigest()!="cc592d594061067830872078cd8e3854a04c113af011fb104b6b01ec7bd6a866":
        raise ValueError("unexpected loader data source")
    images=[
        bytes.fromhex("e219b041").ljust(0xd000,b"\0")+code,
        f"0x00010000\n0x{0x10000+len(code):08x}\n0x00003000\n0x00003004\n".encode(),
        loader.ljust(0x1e000,b"\0")+frozen[0x1e000:],
        f"0x00001000\n0x{0x1000+len(loader):08x}\n0x0001f000\n0x0001f004\n".encode(),
    ]
    with (root/"restart_pin.h").open("x") as out:
        for i,blob in enumerate(images):
            out.write(f"static const unsigned char pin{i}[{len(blob)}]={{\n")
            for offset in range(0,len(blob),32):
                chunk=blob[offset:offset+32]
                if any(chunk):
                    out.write(f"[{offset}]="+",".join(map(str,chunk))+",\n")
            out.write("};\n")
