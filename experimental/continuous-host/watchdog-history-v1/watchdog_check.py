from watchdog_history import history
if not __debug__: raise SystemExit("assertions required")
def row(i,g,t,k):
    return [i,g,t,1]+[0]*10+[k]
def test(delta,k=1,g=1,seen=True):
    return history(dict(continuity_observed_prefix=seen),[row(1,1,100,0),row(2,g,100+delta,k)])
n=6*0x20000
assert test(n)[0]["prior_low_polls_min"]==0
assert test(10)[0]["prior_equal_samples_min"]==5
assert test(n+10,2)[0]["prior_equal_samples_min"]==5
assert test(10,0)==test(10,1,2)==[] and test(10,seen=False) is None
try: test(n,2)
except ValueError: pass
else: raise AssertionError("impossible restart count")
print("Watchdog history boundaries passed")
