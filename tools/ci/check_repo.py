#!/usr/bin/env python3
"""Check a repository: relative links, private data, unexpected binaries and required files. Uses no network."""
import argparse, re, subprocess, sys
from pathlib import Path
from urllib.parse import unquote

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("root", nargs="?", default=".")
p.add_argument("--require", nargs="*", default=[])
a = p.parse_args()
root = Path(a.root).resolve()
files = [f for f in subprocess.check_output(["git", "-C", str(root), "ls-files", "-z"], text=True).split("\0") if f]
tracked, folders, bad = set(files), {"."}, []
for f in files:
    folders.update(str(x.as_posix()) for x in Path(f).parents)


def anchors(text):
    seen, out = {}, set()
    for line in re.sub(r"^```.*?^```", "", text, flags=re.S | re.M).splitlines():
        m = re.match(r"#{1,6}\s+(.*?)\s*#*$", line)
        if m:
            title = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", m[1])
            s = re.sub(r"[^\w\- ]", "", title.lower()).replace(" ", "-")
            out.add(s if s not in seen else f"{s}-{seen[s]}")
            seen[s] = seen.get(s, 0) + 1
        out.update(re.findall(r'<a (?:id|name)="([^"]+)"', line))
    return out


links = 0
for f in files:
    if not f.endswith(".md"):
        continue
    text = (root / f).read_text(encoding="utf-8", errors="replace")
    body = re.sub(r"`[^`\n]*`", "", re.sub(r"^```.*?^```", "", text, flags=re.S | re.M))
    for target in re.findall(r"\]\(<?([^)\s>]+)>?(?:\s+\"[^\"]*\")?\)", body) + re.findall(r'(?:src|href)="([^"]+)"', body):
        if re.match(r"[a-z][a-z0-9+.-]*:|//", target, re.I):
            continue
        links += 1
        path, _, frag = target.partition("#")
        path = unquote(path)
        base = (root / f).parent
        full = (root / path.lstrip("/") if path.startswith("/") else base / path).resolve() if path else root / f
        try:
            rel = full.relative_to(root).as_posix()
        except ValueError:
            rel = None
        if rel is None or (rel not in tracked and rel not in folders):
            bad.append(f"{f}: broken link {target}")
        elif frag and rel.endswith(".md") and frag.lower() not in anchors(full.read_text(encoding="utf-8", errors="replace")):
            bad.append(f"{f}: missing heading {target}")

SECRET = re.compile(
    r"-----BEGIN [A-Z ]*PRIVATE KEY-----|gh[pousr]_[A-Za-z0-9]{30,}|github_pat_\w{30,}|\bgrin1[02-9ac-hj-np-z]{40,}"
    r"|\b100\.(?:6[4-9]|[7-9]\d|1[01]\d|12[0-7])\.\d{1,3}\.\d{1,3}\b|[\w.+-]+@(?:gmail|outlook|hotmail|proton\w*|icloud)\.\w+"
    r"|\b(?:192\.168\.(?!1\.(?:1|113)\b)\d{1,3}\.\d{1,3}|10\.\d{1,3}\.\d{1,3}\.\d{1,3})\b(?!\.\d)")
BINARY_OK = re.compile(r"\.(?:jpe?g|png|webp|woff2?|frames|raw)$")
for f in files:
    data = (root / f).read_bytes()
    if b"\0" in data[:8000] and not BINARY_OK.search(f):
        bad.append(f"{f}: unexpected binary file")
    if re.search(r"\.(?:img|squashfs|bin|elf|pem|key|pcap)(?:\.\w+)?$", f) or Path(f).name == ".env":
        bad.append(f"{f}: file type must stay out of the repository")
    if not BINARY_OK.search(f):
        for m in SECRET.finditer(data.decode("utf-8", errors="replace")):
            bad.append(f"{f}: possible private data near offset {m.start()}")
for f in a.require:
    if f not in tracked and f not in folders:
        bad.append(f"missing required path {f}")
print("\n".join(bad))
print(f"{len(files)} files, {links} internal links, {len(bad)} problems")
sys.exit(bool(bad))
