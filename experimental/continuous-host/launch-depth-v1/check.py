from depth import reconcile


report=dict(session=81,mcu_snapshot=dict(journal_broken=False,journal_through=25,trace_blind=True),
            replacement_turns=dict(launch_turns={1:1,2:30,3:None}))
raw=b"G1LD1 81 2 1\n1 1 1 0 0\n2 16 30 1 1\n"
rows=[[1,1,30,1,1,34,1,1,1,1,36,10,1,0,1]]
r=reconcile(raw,report,rows)
assert r['unknown_launches']==[3] and r['censored'] and r['samples'][2]['retained_unsent']==1
# Same-turn retirement could occur on either side of the launch.
rows.append([2,1,5,1,1,10,1,1,1,1,30,10,1,0,0])
for depth in (1,2):
    sample=raw.replace(b"16 30 1 1",f"16 30 {depth} 1".encode())
    assert reconcile(sample,report,rows)['samples'][2]['retained']==depth
# Clean replacement clears prior results before the launch event.
clears=[[1,1,20,1,1,0,0,0,0,0,30,8,0,2,0],
        [2,1,10,1,1,15,1,1,0,0,30,9,0,2,0]]
z=reconcile(raw.replace(b"16 30 1 1",b"16 30 0 0"),report,clears)['samples'][2]
assert z['before_clear']==2 and z['retained']==0 and z['cleared_unsent']==z['cleared_sent']==1
for bad in (b"16 30 0 0",b"16 30 1 0",b"16 30 3 1",b"26 30 1 1",b"16 31 1 1"):
    try: reconcile(raw.replace(b"16 30 1 1",bad),report,rows)
    except ValueError: continue
    raise AssertionError(bad)
print("Launch depth ties, clears, unknown tail and inconsistent observations checked")
