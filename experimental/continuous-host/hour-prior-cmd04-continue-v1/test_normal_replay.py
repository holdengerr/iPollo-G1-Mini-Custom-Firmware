"""Ordinary-path regression with the frozen fake-pool harness and candidate host."""
import json
import os
from pathlib import Path

replay=Path(os.environ["G1_FROZEN_REPLAY"])
text=replay.read_text(encoding="utf-8")
old='str(V3 / "custom_mcu_host_async_compact_v3.lua"), tty'
assert text.count(old)==1
text=text.replace(old,'os.environ["G1_CANDIDATE_HOST"], tty',1)
scope={"__file__":str(replay),"__name__":"candidate_regression"}
exec(compile(text,str(replay),"exec"),scope)
print(json.dumps([scope["run"](late=True),scope["run"](stale=True),
                  scope["run"](two_work=True,min_dwell_s=20,external_cutoff=True)],indent=2))
