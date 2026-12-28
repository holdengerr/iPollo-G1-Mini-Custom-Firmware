"""Diagnostic only, after v2 ledger, cycle, schedule and lifecycle verification."""
def compare(credit,ledger,rows,report):
    if not report["continuity_observed_prefix"]:
        return None
    if ledger[:8]!=b"G1PL0002":
        raise ValueError("requires v2 ledger")
    jobs=report["by_generation"]
    results={r[0]:r for r in rows}
    skipped=dict(nonadmitted=0,later_capture=0,reused_header=0,no_extraction=0)
    samples=[]
    accepted={int(f[1]) for f in (line.split() for line in credit.splitlines())
              if f[0]==b"S" and f[6]==b"3"}
    for line in credit.splitlines():
        f=line.split()
        if f[0]!=b"L":
            continue
        i,g,_,a,pid=map(int,f[1:6])
        r=results[pid]
        seen=ledger[24+512*i+507]
        if r[1]!=seen or jobs[g]["assignment"]!=a or seen<g:
            raise ValueError("inconsistent origin")
        if f[7:9]!=[b"1",b"1"]:
            skipped["nonadmitted"]+=1
        elif seen!=g:
            skipped["later_capture"]+=1
        elif any(jobs[j]["assignment"]==a for j in range(1,g)):
            skipped["reused_header"]+=1
        elif not all((r[3],r[4],r[6],r[7])):
            skipped["no_extraction"]+=1
        else:
            b=24+512*i
            seed=int.from_bytes(ledger[b+302:b+304],"big")
            nonce=int.from_bytes(ledger[b+324:b+326],"big")
            delta=(nonce-seed)&65535
            samples.append(dict(proof_id=pid,generation=g,upper_delta=delta,
                                extraction_rescues=r[14],equal=delta==r[14],
                                accepted=i in accepted))
    return dict(samples=samples,skipped=skipped)
