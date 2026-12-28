from turns import turns
if not __debug__: raise SystemExit("assertions required")

class Parser:
    @staticmethod
    def need(ok):
        if not ok:
            raise ValueError("invalid receipt")

    @staticmethod
    def fields(line,name,count):
        kind,*values=line.split()
        Parser.need(kind==name and len(values)==count)
        return list(map(int,values))

m=Parser
life=["runs 0 0 0 0","RJOB 1 0 0","RJOB 2 0 0","schedule 2 12000",
      "issue 1 1 1 1 1","issue 2 2 2 2 2","status 1 2","epochs 1",
      "LAUNCH 1 1 1 1 5","LAUNCH 2 1 1 1 30",
      "result 1 1 30 1 1 41 1 1 1 1 45 8 1 0 0",
      "result 2 2 30 1 1 64 1 1 1 1 72 8 1 0 0","END 0 0"]
out=turns(m,life,8,2)["results"]
assert out[1]["extract_on_next_launch_turn"] and out[1]["first_complete_minus_next_launch"]==11
assert out[2]["extract_after_launch_turns"]==0
gap=life[:9]+["LAUNCH 2 1 1 0 0",life[10],life[-1]]
assert turns(m,gap,8,2)["results"][1]["extract_on_next_launch_turn"] is None
def change_first(row,turn):
    copy=life[:]
    fields=copy[row].split()
    fields[6]=str(turn)
    copy[row]=" ".join(fields)
    return copy
assert turns(m,change_first(10,34),8,2)["results"][1]["first_complete_minus_next_launch"]==4
for bad in [change_first(10,31),change_first(10,33),change_first(11,44),
            life[:9]+["LAUNCH 2 1 2 1 30"]+life[10:],life[:9]+life[10:],life[:9]+["LAUNCH 2 1 1 1 29"]+life[10:],
            gap[:-1]+life[-2:],life[:9]+["LAUNCH 2 1 1 0 30"]+life[10:]]:
    try: turns(m,bad,8,2)
    except ValueError: pass
    else: raise AssertionError("bad evidence")
print("Launch alignment, gap and contradictory receipt checks passed")
