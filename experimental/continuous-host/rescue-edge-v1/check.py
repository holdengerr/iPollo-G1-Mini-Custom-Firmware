from edge import reconcile
snap=dict(journal_through=7,journal_event_turn=12,trace_blind=True,journal_broken=False)
report=dict(session=81,mcu_snapshot=snap,replacement_turns=dict(launch_turns={1:1}),
            by_generation={1:dict(observed_rescue_mask=1)})
a=b"G1E1 81 7 1 1\n5 10 1 1 1\n"
row=[1,1,10,1,1,11,1,1,1,1,12,10,1,0,0]
v=reconcile(a,report,[row],{(1,1)},{(1,1)})
assert v['censored'] and v['pairs'][0]['credited']
for bad in (b'5 10 1 1 0',b'5 10 1 2 1',b'5 11 1 1 1'):
    try: reconcile(a.replace(b'5 10 1 1 1',bad),report,[row],set(),set())
    except ValueError: continue
    raise AssertionError
snap.update(journal_through=12)
b=b"G1E1 81 12 1 1\n8 10 1 1 2\n"
v=reconcile(b,report,[row,[2]+row[1:]],{(1,1)},{(1,1)})
assert v['pairs'][0]['same_turn_enqueues']==2 and not v['pairs'][0]['credited']
print("same-turn cases and mismatched credit identities checked")
