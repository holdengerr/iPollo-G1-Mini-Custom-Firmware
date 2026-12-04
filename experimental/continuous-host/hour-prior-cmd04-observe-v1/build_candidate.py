"""Deterministically insert the observational prior-CMD04 branch into frozen hour-v8 Lua."""
import argparse
from hashlib import sha256
from pathlib import Path

HERE=Path(__file__).resolve().parent
BASE_SHA="b9ed7d5d70c0ba2653e841cc0382ecd8cda1c2ce8e16825fffc96df883f0ecf8"
CANDIDATE_SHA="b4210e03bf42083f2fea586c6b4d70e35e975df80eac9911fbe1e9d01f89ab54"
ANCHOR=(b'          elseif cmd==4 then\n'
        b'            assert(frame_ok(frame,4,186) and frame:byte(4)==0,"CMD04 CRC, node or length error")\n')

def build(base):
    if sha256(base).hexdigest()!=BASE_SHA: raise ValueError("frozen hour host SHA mismatch")
    if base.count(ANCHOR)!=1: raise ValueError("CMD04 insertion anchor mismatch")
    branch=(HERE/"prior_cmd04_branch.lua.inc").read_bytes().replace(b"\r\n",b"\n")
    result=base.replace(ANCHOR,ANCHOR+branch,1)
    helper=(HERE/"prior_ack_pending_helper.lua.inc").read_bytes().replace(b"\r\n",b"\n")
    helper_anchor=b"local function pool_config()"
    if result.count(helper_anchor)!=1: raise ValueError("helper anchor mismatch")
    result=result.replace(helper_anchor,helper+helper_anchor,1)
    if sha256(result).hexdigest()!=CANDIDATE_SHA: raise ValueError("candidate SHA mismatch")
    return result

if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--base",required=True,type=Path)
    p.add_argument("--output",type=Path)
    a=p.parse_args()
    result=build(a.base.read_bytes())
    if result!=(HERE/"custom_mcu_host_prior_cmd04_observe_v1.lua").read_bytes():
        raise SystemExit("checked-in source differs from build")
    if a.output:a.output.write_bytes(result)
    print("candidate_sha256="+sha256(result).hexdigest())
