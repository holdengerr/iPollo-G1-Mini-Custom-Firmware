from opportunity import opportunities
if not __debug__: raise SystemExit("assertions required")
def sample(span,observed=0,clean=True):
    return opportunities(dict(continuity_observed_prefix=clean,
        replacement_turns=dict(launch_turns={1:100,2:100+span,3:None}),
        by_generation={1:dict(rescue_runs_lower_bound=observed),
                       2:dict(refresh=True),3:dict(refresh=False)}))
for n in range(1,4):
    threshold=n*786432
    assert sample(threshold-1)[0]["possible_max"]==n-1
    assert sample(threshold,n)==[dict(job=1,turns=threshold,next_is_refresh=True,observed_min=n,possible_max=n)]
    try: sample(threshold-1,n)
    except ValueError: pass
    else: raise AssertionError("impossible recovery")
assert sample(5000000)[0]["possible_max"]==3 and sample(1,clean=False) is None
print("Recovery interval, cap and unknown tail passed")
