"""Apply to a disposable copy of the staged direct admission unit only."""
from pathlib import Path


def apply(source):
    helper=Path(__file__).with_name("pending_refresh.inc").read_text()
    hook="static enum gl_verdict evaluate("
    before="            if (!preview) ++a->ambiguous;"
    assert source.count(hook)==source.count(before)==1
    return source.replace(hook,helper+"\n"+hook).replace(before,
        "            if (pending_refresh(a,j,other)) continue;\n"+before)
