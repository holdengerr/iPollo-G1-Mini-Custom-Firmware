#!/usr/bin/env python3
"""Run the offline tests listed in tests.txt. Nothing here contacts a miner.

On Linux each test runs in its own empty network namespace when the system allows it.
A test whose tools are missing is reported as skipped. --strict makes a skip a failure.
"""
import argparse, os, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument("names", nargs="*", help="run only tests whose name contains one of these")
p.add_argument("--jobs", type=int, default=min(12, os.cpu_count() or 2))
p.add_argument("--timeout", type=int, default=120)
p.add_argument("--strict", action="store_true")
a = p.parse_args()

env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1", LUA_PATH=f"{HERE}/lua/?.lua;;")
env.setdefault("CC", "gcc")
env.setdefault("LUA", shutil.which("lua5.1") or "")
env.setdefault("NODE", shutil.which("node") or "")
arm = env.get("ARM_CC") or shutil.which("arm-none-linux-gnueabihf-gcc") or ""
if arm:
    env["ARM_CC"] = arm
rv = env.get("G1_RISCV_TOOL_BIN")
have = {
    "-": True, "cc": bool(shutil.which("cc")), "linux": sys.platform == "linux",
    "lua": bool(env["LUA"]), "node": bool(env["NODE"]), "arm": bool(arm),
    "qemu": bool(shutil.which("qemu-arm")),
    "riscv": bool(rv and list(Path(rv).glob("riscv32-esp-elf-gcc*"))),
    "research": bool(env.get("G1_RESEARCH_REPO")),
}
isolate = []
if have["linux"] and not subprocess.run(["unshare", "-rn", "true"], capture_output=True).returncode:
    isolate = ["unshare", "-rn"]


def run(row):
    name, needs, cwd, cmd = row
    missing = [n for n in needs.split() if not have[n]]
    if missing:
        return name, "skip", "needs " + " ".join(missing), 0
    start = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="g1t") as t:
        try:
            r = subprocess.run(isolate + ["sh", "-c", cmd], cwd=ROOT / cwd, env=dict(env, T=t), stdin=subprocess.DEVNULL,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=a.timeout)
            state, out = ("ok" if r.returncode == 0 else "FAIL"), r.stdout.decode(errors="replace")
        except subprocess.TimeoutExpired:
            state, out = "FAIL", "timed out"
    return name, state, out.strip()[-1500:], time.monotonic() - start


rows = [tuple(x.strip() for x in line.split("|", 3)) for line in (HERE / "tests.txt").read_text().splitlines()
        if line.strip() and not line.startswith("#")]
if a.names:
    rows = [r for r in rows if any(n in r[0] for n in a.names)]
with ThreadPoolExecutor(a.jobs) as pool:
    results = list(pool.map(run, rows))
for name, state, out, took in results:
    print(f"{state:5}{took:6.1f}s  {name}" + (f"  ({out})" if state == "skip" else ""))
    if state == "FAIL":
        print("    " + out.replace("\n", "\n    "))
count = {s: sum(r[1] == s for r in results) for s in ("ok", "skip", "FAIL")}
print(f"{count['ok']} passed, {count['skip']} skipped, {count['FAIL']} failed. Network isolated: {'yes' if isolate else 'no'}")
sys.exit(bool(count["FAIL"] or (a.strict and count["skip"]) or not results))
