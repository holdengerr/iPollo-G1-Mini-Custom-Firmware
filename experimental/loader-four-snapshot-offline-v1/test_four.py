from __future__ import annotations

from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
BUILD=HERE/".build"
BASE=ROOT/"experimental/fixtures/custom-mcu-loader-v1.2.1.c"
NAMES=("Mini-G22.bin","Mini-G22.txt","Mini-G22-Loader.bin","Mini-G22-Loader.txt")
ARM_CC=Path(os.environ.get("ARM_CC", "arm-none-linux-gnueabihf-gcc"))
ARM_SYSROOT=Path(os.environ.get("ARM_SYSROOT", str(ARM_CC.parent.parent/"arm-none-linux-gnueabihf/libc")))
ARM_AVAILABLE=shutil.which("qemu-arm") and shutil.which(str(ARM_CC)) and ARM_SYSROOT.is_dir()


class FourSnapshot(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        BUILD.mkdir(exist_ok=True)
        subprocess.run(["gcc","-O2","-Wall","-Wextra","-Werror","-o",str(BUILD/"baseline.x86"),str(BASE)],check=True)
        subprocess.run(["gcc","-O2","-Wall","-Wextra","-Werror","-o",str(BUILD/"custom-mcu-loader-four-v1.x86"),str(HERE/"custom-mcu-loader-four-v1.c")],check=True)
        subprocess.run(["gcc","-shared","-fPIC","-O2","-Wall","-Wextra","-Werror","-o",str(BUILD/"fake_i2c.so"),str(HERE/"fake_i2c.c"),"-ldl"],check=True)
        if ARM_AVAILABLE:
            subprocess.run([str(ARM_CC),"-O2","-Wall","-Wextra","-Werror","-o",str(BUILD/"custom-mcu-loader-four-v1.arm.dyn"),str(HERE/"custom-mcu-loader-four-v1.c")],check=True)
            subprocess.run([str(ARM_CC),"-shared","-fPIC","-O2","-Wall","-Wextra","-Werror","-o",str(BUILD/"fake_i2c.arm.so"),str(HERE/"fake_i2c.c"),"-ldl"],check=True)
        cls.temp=tempfile.TemporaryDirectory(prefix="four-snapshot-test-")
        cls.root=Path(cls.temp.name)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        self.work=self.root/self.id().rsplit(".",1)[-1]
        self.work.mkdir()
        self.fw=self.work/"fw";self.fw.mkdir()
        (self.fw/NAMES[0]).write_bytes(bytes(range(16)) + bytes(240) + bytes(range(16,32)))
        (self.fw/NAMES[1]).write_text("0x100\n0x110\n0x0\n0x10\n")
        (self.fw/NAMES[2]).write_bytes(bytes(range(32,64)))
        (self.fw/NAMES[3]).write_text("0x1000\n0x1010\n0x1010\n0x1020\n")
        p=subprocess.run([str(BUILD/"baseline.x86"),"--status","--bus","99","--firmware-dir",str(self.fw)],capture_output=True,text=True)
        m=re.search(r"expected app_code=(0x[0-9a-f]+) app_data=(0x[0-9a-f]+) loader_code=(0x[0-9a-f]+) loader_data=(0x[0-9a-f]+)",p.stdout)
        self.assertIsNotNone(m,p.stdout+p.stderr)
        self.crcs=dict(zip(("G1_FAKE_APP_CODE_CRC","G1_FAKE_APP_DATA_CRC","G1_FAKE_LOADER_CODE_CRC","G1_FAKE_LOADER_DATA_CRC"),m.groups()))
        self.pins=[sha256((self.fw/name).read_bytes()).hexdigest() for name in NAMES]
        self.receipt=self.work/"four-open.receipt"

    def invoke(self,exe,pinned=False,log="trace",fail=None,swap=None,receipt=None,arm=False):
        env=dict(os.environ,G1_FAKE_I2C_LOG=str(self.work/log),**self.crcs)
        if not arm:env["LD_PRELOAD"]=str(BUILD/"fake_i2c.so")
        if fail is not None:env["G1_FAKE_FAIL_AFTER_WRITES"]=str(fail)
        if swap is not None:
            env["G1_FAKE_SWAP_APP_PATH"]=str(self.fw/"Mini-G22.bin")
            env["G1_FAKE_SWAP_REPLACEMENT"]=str(swap)
        cmd=[str(BUILD/exe),"--bus","0","--load","--app-mode-load","--force-load","--stock-write-compat","--firmware-dir",str(self.fw),"--quiet"]
        if arm:
            interpreter=ARM_SYSROOT/"lib/ld-linux-armhf.so.3"
            libraries=str(ARM_SYSROOT/"lib")+":"+str(ARM_SYSROOT/"usr/lib")
            cmd=["qemu-arm","-L","/",str(interpreter),"--library-path",libraries,
                 "--preload",str(BUILD/"fake_i2c.arm.so"),*cmd]
        if pinned:
            p=self.pins
            cmd.extend(["--app-sha256",p[0],"--app-map-sha256",p[1],"--loader-bin-sha256",p[2],
                        "--loader-map-sha256",p[3],"--opened-four-receipt",str(receipt or self.receipt)])
        result=subprocess.run(cmd,env=env,capture_output=True,text=True,timeout=20)
        trace=self.work/log
        return result,trace.read_bytes() if trace.exists() else b""

    def test_default_path_mode_parity(self):
        a,at=self.invoke("baseline.x86",log="baseline-default")
        b,bt=self.invoke("custom-mcu-loader-four-v1.x86",log="candidate-default")
        self.assertEqual((a.returncode,b.returncode),(0,0),(a.stderr,b.stderr))
        self.assertEqual(at,bt)
        self.assertEqual(a.stdout,b.stdout)

    def test_four_snapshots_same_transfer_and_receipt(self):
        a,at=self.invoke("baseline.x86",log="baseline-pinned")
        b,bt=self.invoke("custom-mcu-loader-four-v1.x86",pinned=True,log="candidate-pinned")
        self.assertEqual((a.returncode,b.returncode),(0,0),(a.stderr,b.stderr))
        self.assertEqual(at,bt)
        self.assertIn("crc live app_code="+self.crcs["G1_FAKE_APP_CODE_CRC"],b.stdout)
        receipt=json.loads(self.receipt.read_bytes())
        self.assertTrue(receipt["opened"])
        for field,pin in zip(("app_sha256","app_map_sha256","loader_bin_sha256","loader_map_sha256"),self.pins):
            self.assertEqual(receipt[field],pin)
        for field,name in zip(("app_bytes","app_map_bytes","loader_bin_bytes","loader_map_bytes"),NAMES):
            self.assertEqual(receipt[field],(self.fw/name).stat().st_size)

    def test_path_swap_after_snapshot_keeps_transfer(self):
        a,at=self.invoke("baseline.x86",log="baseline-swap")
        self.assertEqual(a.returncode,0,a.stderr)
        replacement=self.work/"replacement.bin"
        replacement.write_bytes(b"X"*(self.fw/"Mini-G22.bin").stat().st_size)
        b,bt=self.invoke("custom-mcu-loader-four-v1.x86",pinned=True,log="candidate-swap",swap=replacement)
        self.assertEqual(b.returncode,0,b.stderr)
        self.assertEqual(at,bt)
        self.assertEqual(json.loads(self.receipt.read_bytes())["app_sha256"],self.pins[0])
        self.assertNotEqual(sha256((self.fw/"Mini-G22.bin").read_bytes()).hexdigest(),self.pins[0])

    def test_wrong_digest_before_i2c(self):
        self.pins[0]="0"*64
        p,trace=self.invoke("custom-mcu-loader-four-v1.x86",pinned=True,log="wrong")
        self.assertNotEqual(p.returncode,0)
        self.assertEqual(trace,b"")
        self.assertFalse(self.receipt.exists())

    def test_wrong_map_digest_before_i2c(self):
        self.pins[1]="0"*64
        p,trace=self.invoke("custom-mcu-loader-four-v1.x86",pinned=True,log="wrong-map")
        self.assertNotEqual(p.returncode,0)
        self.assertEqual(trace,b"")
        self.assertFalse(self.receipt.exists())

    def test_receipt_failure_before_i2c(self):
        self.receipt.write_text("preexisting\n")
        p,trace=self.invoke("custom-mcu-loader-four-v1.x86",pinned=True,log="existing")
        self.assertNotEqual(p.returncode,0)
        self.assertEqual(trace,b"")
        self.assertEqual(self.receipt.read_text(),"preexisting\n")

    def test_missing_receipt_parent_before_i2c(self):
        missing=self.work/"missing"/"opened.receipt"
        p,trace=self.invoke("custom-mcu-loader-four-v1.x86",pinned=True,log="missing",receipt=missing)
        self.assertNotEqual(p.returncode,0)
        self.assertEqual(trace,b"")
        self.assertFalse(missing.exists())

    def test_symlinked_receipt_parent_before_i2c(self):
        linked=self.work/"linked"
        linked.symlink_to(self.work, target_is_directory=True)
        receipt=linked/"opened.receipt"
        p,trace=self.invoke("custom-mcu-loader-four-v1.x86",pinned=True,log="symlink-parent",receipt=receipt)
        self.assertNotEqual(p.returncode,0)
        self.assertEqual(trace,b"")
        self.assertFalse((self.work/"opened.receipt").exists())

    def test_interrupted_transfer_is_opened_only(self):
        p,trace=self.invoke("custom-mcu-loader-four-v1.x86",pinned=True,log="interrupted",fail=20)
        self.assertNotEqual(p.returncode,0)
        self.assertEqual(len(trace),20*8)
        self.assertTrue(self.receipt.exists())
        self.assertTrue(json.loads(self.receipt.read_bytes())["opened"])
        self.assertNotIn("stage=verify result=ok",p.stderr)

    @unittest.skipUnless(ARM_AVAILABLE,"ARM QEMU/toolchain unavailable")
    def test_arm_qemu_fake_i2c_parity(self):
        a,at=self.invoke("baseline.x86",log="baseline-arm")
        b,bt=self.invoke("custom-mcu-loader-four-v1.arm.dyn",pinned=True,log="qemu-arm",arm=True)
        self.assertEqual((a.returncode,b.returncode),(0,0),(a.stderr,b.stderr))
        self.assertEqual(at,bt)
        self.assertEqual(json.loads(self.receipt.read_bytes())["app_sha256"],self.pins[0])

if __name__=="__main__":unittest.main()
