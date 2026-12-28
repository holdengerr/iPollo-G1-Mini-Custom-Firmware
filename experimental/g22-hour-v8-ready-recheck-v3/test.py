"""Native hosted MMIO trace of the linked-runtime backend source."""
import shutil
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
CORE = HERE / "async_core.c"
with tempfile.TemporaryDirectory(prefix="async-backend-") as scratch:
    exe = Path(scratch) / "test_backend"
    if shutil.which("gcc"):
        subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-DTIMER3_MIN_EVENT_GAP=4096", "-DPROGRESS_SAMPLE_INTERVAL=16",
                        str(HERE / "test_backend.c"), str(CORE), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    else:
        def path_in_wsl(p):
            return subprocess.check_output(["wsl", "--exec", "wslpath", "-u", str(p)], text=True).strip()
        target = path_in_wsl(exe)
        subprocess.run(["wsl", "--exec", "gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-DTIMER3_MIN_EVENT_GAP=4096", "-DPROGRESS_SAMPLE_INTERVAL=16",
                        path_in_wsl(HERE / "test_backend.c"), path_in_wsl(CORE), "-o", target], check=True)
        subprocess.run(["wsl", "--exec", target], check=True)
