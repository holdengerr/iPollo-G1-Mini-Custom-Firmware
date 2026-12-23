"""Run on Linux with python3. Call the JSON writer only, without device I/O."""
import json
from pathlib import Path
import subprocess
import tempfile


def test_railmon_json():
    native = Path(__file__).resolve().parents[1] / "src/miner/native"
    harness = r"""
#define main monitor_main
#include "g1-railmon.c"
#undef main
int main(void) {
  const char *page = "0xc0-active-page";
  write_json("empty", 0, -1, -1, -1, -1, -1, -1, page, "profile");
  write_json("partial", 1, -1, -1, -1, -1, -1, 83, page, "profile");
  write_json("fallback", 1, 1060, 1480, 462, 70, -1, 119, "0x60-active-mini", "0x62-active-mini");
  write_json("readback", 1, 1060, -1, 462, 70, 3300, 119, page, "profile");
  return 0;
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-I", native,
                        "-x", "c", "-", "-o", "writer"], input=harness,
                       text=True, cwd=tmp, check=True)
        subprocess.run(["./writer"], cwd=tmp, check=True)
        for name in ("empty", "partial", "fallback", "readback"):
            sample = json.loads((Path(tmp) / name).read_text())
            core, ddr = (sample["rails"][key] for key in ("core", "ddr"))
            assert sample["ok"] == (name != "empty")
            assert ("error" in sample) == (name == "empty")
            assert core["dev"] == ("0x60-active-mini" if name == "fallback" else "0xc0-active-page")
            assert ddr["vout_mv"] == (1480 if name == "fallback" else -1)
            assert ddr["vout_source"] == ("vout_command_x2" if name == "fallback" else "missing")
            assert core["vout_source"] == {"fallback": "vout_command_x2",
                                           "readback": "read_vout"}.get(name, "missing")
            assert core["vin_source"] == ("read_vin" if name == "readback" else "missing")
            assert core["pin_source"] == ("missing" if name == "empty" else "0xc0-global/0x97")
            if name in ("fallback", "readback"):
                assert (core["vout_mv"], core["iout_a"], core["pout_w"]) == (1060, 46.2, 70)
                assert core["iout_source"] == "0xc0-active-page/0x8c"
                assert core["pout_source"] == "0xc0-active-page/0x96"
            else:
                assert core["iout_source"] == core["pout_source"] == "missing"


if __name__ == "__main__":
    test_railmon_json()
