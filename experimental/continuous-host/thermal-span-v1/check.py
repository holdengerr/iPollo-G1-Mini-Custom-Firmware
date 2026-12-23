from span_rule import apply,guard
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess as sp
here=Path(__file__).resolve().parent
import sys
if not __debug__: raise SystemExit("assertions required")
host=Path(sys.argv[1]).resolve()
s=(host/"src/receiver.c").read_text()
with TemporaryDirectory() as d:
    src=Path(d)/"receiver.c"
    exe=Path(d)/"check"
    for original in (1,0):
        src.write_text(s if original else apply(s))
        sp.run(["cc","-O2","-Isrc","-Iprotocol",
                f"-DORIGINAL={original}",here/"check.c",src,"protocol/wire.c","-o",exe],cwd=host,check=True)
        sp.run([exe],check=True)
for tagged,limit in [(False,999),(True,995)]:
    for age in (limit,limit+1):
        try:
            guard(lambda *args: True)([(2,1025-age,1025,1,2)],[(1,2,1025-age,1,1,2)] if tagged else [],[],0)
        except ValueError: assert age>limit
        else: assert age==limit
print("Native original and revised receiver, 24/28 byte grant boundaries and scorer predicate passed")
