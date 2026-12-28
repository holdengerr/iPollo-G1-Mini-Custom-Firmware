"""Assemble pinned sources without fetching, installing or running any target code."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tarfile
from tempfile import TemporaryFile

HERE = Path(__file__).resolve().parent
TRACKS = json.loads((HERE / "tracks.json").read_text())
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("destination", type=Path)
parser.add_argument("--track", choices=[*TRACKS, "all"], default="stable")
args = parser.parse_args()
selected = TRACKS if args.track == "all" else {args.track: TRACKS[args.track]}
env = dict(os.environ, GIT_ALLOW_PROTOCOL="", GIT_NO_LAZY_FETCH="1",
           GIT_NO_REPLACE_OBJECTS="1")
git = ["git", "-C", str(HERE.parents[1])]
for track, entry in selected.items():
    if subprocess.run(git + ["cat-file", "-e", entry["commit"] + "^{commit}"],
                      env=env, stderr=subprocess.DEVNULL).returncode:
        parser.error(f"Missing {track} commit {entry['commit']} from {entry['ref']}. "
                     "Restore the pinned history before extracting.")
dest = args.destination.resolve()
dest.mkdir()
for track, entry in selected.items():
    with TemporaryFile() as archive:
        subprocess.run(git + ["archive", "--format=tar", entry["commit"], "--",
                              *entry["paths"]], env=env, stdout=archive, check=True)
        archive.seek(0)
        with tarfile.open(fileobj=archive) as contents:
            if any(not (m.isfile() or m.isdir()) for m in contents):
                raise ValueError("Source archive contains a link or special file")
            contents.extractall(dest / track, filter="data")
(dest / "revisions.json").write_bytes((json.dumps(selected, indent=2) + "\n").encode())
with (dest / "SHA256SUMS").open("x", encoding="utf-8", newline="\n") as manifest:
    for path in sorted(dest.rglob("*")):
        if path.is_file() and path != dest / "SHA256SUMS":
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            print(digest, path.relative_to(dest).as_posix(), sep="  ", file=manifest)
