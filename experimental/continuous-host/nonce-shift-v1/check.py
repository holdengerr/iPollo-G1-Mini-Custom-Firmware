from nonce_shift import compare
if not __debug__: raise SystemExit("use assertions")

def probe(seed,nonce,epoch,refresh=False):
    ledger=bytearray(536)
    ledger[:8]=b"G1PL0002"
    ledger[24+302:24+304]=seed.to_bytes(2,"big")
    ledger[24+324:24+326]=nonce.to_bytes(2,"big")
    ledger[24+507]=2
    report=dict(continuity_observed_prefix=True,by_generation={1:dict(assignment=2 if refresh else 1),2:dict(assignment=2)})
    rows=[[1,2,10,1,1,14,1,1,0,0,0,0,0,0,epoch]]
    return compare(b"L 0 2 1 2 1 1 1 1\nS 0 1000 10 11 12 3\n",ledger,rows,report)
assert probe(65535,0,1)["samples"][0]["equal"]
assert not probe(65535,0,0)["samples"][0]["equal"]
assert probe(1,1,0,True)["skipped"]["reused_header"]==1
assert probe(1,1,0)["samples"][0]["accepted"]
print("Modulo, mismatch, refresh and accepted checks passed")
