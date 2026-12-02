"""Exercise QBE IR generation and the compiler CLI with the real backend."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class QbeBackend(unittest.TestCase):
    compiler = None

    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="lemon-qbe-")
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)

    def write(self, name, source):
        path = self.work / name
        path.write_text(source)
        return path

    def compile(self, *args, **kwargs):
        kwargs.setdefault("check", True)
        return subprocess.run([self.compiler, *args], timeout=20, **kwargs)

    def test_driver_modes(self):
        source = self.write(
            "program with spaces.c",
            """
            struct Point { int x; double y; };
            struct Point move(struct Point point, int dx) {
                point.x += dx;
                return point;
            }
            int main(void) {
                struct Point point = {20, 2.0};
                point = move(point, 20);
                return point.x + (int)point.y;
            }
            """,
        )
        assembly, obj, exe = [source.with_suffix(suffix) for suffix in (".s", ".o", "")]
        ir = self.compile("--qbe", source, capture_output=True, text=True).stdout
        self.assertIn("export function w $main(", ir)
        self.assertIn("call $move(", ir)
        alias = self.compile("--tacky", source, capture_output=True, text=True).stdout
        self.assertEqual(alias, ir)

        missing_qbe = {**os.environ, "QBE": str(self.work / "missing-qbe")}
        self.compile("--qbe", source, env=missing_qbe, stdout=subprocess.DEVNULL)
        rejected = self.compile(
            "--codegen", source, env=missing_qbe, capture_output=True, check=False
        )
        self.assertNotEqual(rejected.returncode, 0)
        self.assertIn(b"missing-qbe", rejected.stderr)

        self.compile("--codegen", source)
        self.assertFalse(assembly.exists())
        self.compile("-S", source)
        self.assertIn("main:", assembly.read_text())
        assembly.unlink()

        self.compile("-c", source)
        self.assertTrue(obj.is_file())
        self.assertFalse(assembly.exists())
        subprocess.run(["gcc", obj, "-o", exe], check=True, timeout=20)
        from_object = subprocess.run([exe], timeout=20)
        self.assertEqual(from_object.returncode, 42)
        exe.unlink()

        self.compile(source)
        result = subprocess.run([exe], timeout=20)
        self.assertEqual(result.returncode, 42)
        self.assertFalse(assembly.exists())

    def test_stack_alignment(self):
        source = self.write(
            "aligned.c",
            """
            int main(void) {
                int n = 0;
                char a[16];
                return (unsigned long)a % 16 + (unsigned long)&n % 4;
            }
            """,
        )
        self.compile(source)
        subprocess.run([source.with_suffix("")], check=True, timeout=20)

    def test_short_circuit_and_discarded_return(self):
        source = self.write(
            "control.c",
            """
            int called;
            int record_call(void) { called = 42; }
            int main(void) {
                int skipped = 0 && skipped;
                record_call();
                return called + skipped;
            }
            """,
        )
        self.compile(source)
        result = subprocess.run([source.with_suffix("")], timeout=20)
        self.assertEqual(result.returncode, 42)

    @unittest.skipUnless(
        sys.platform == "linux" and os.uname().machine == "x86_64",
        "exercises the SysV AMD64 aggregate ABI with a Linux guard page",
    )
    def test_aggregate_abi_at_page_boundary(self):
        page_size = os.sysconf("SC_PAGE_SIZE")
        source = self.write(
            "aggregate.c",
            """
            struct Small { char c; };
            extern struct Small last_byte;
            int take(struct Small s);
            int pass_global(void) { return take(last_byte); }
            struct Small return_global(void) { return last_byte; }
            """,
        )
        peer = self.write(
            "peer.c",
            f"""
            #include <sys/mman.h>
            struct Small {{ char c; }};
            char pages[{2 * page_size}] __attribute__((aligned({page_size})));
            asm(".globl last_byte\\n.set last_byte, pages + {page_size - 1}");
            int take(struct Small s) {{ return s.c; }}
            int pass_global(void);
            struct Small return_global(void);
            int main(void) {{
                pages[{page_size - 1}] = 42;
                if (mprotect(pages + {page_size}, {page_size}, PROT_NONE)) return 1;
                if (pass_global() != 42) return 2;
                return return_global().c != 42;
            }}
            """,
        )
        self.compile("-c", source)
        exe = source.with_suffix("")
        args = ["gcc", source.with_suffix(".o"), peer, "-o", exe]
        subprocess.run(args, check=True, timeout=20)
        subprocess.run([exe], check=True, timeout=20)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    args, unittest_args = parser.parse_known_args()
    QbeBackend.compiler = args.compiler.resolve()
    unittest.main(argv=[sys.argv[0], *unittest_args])
