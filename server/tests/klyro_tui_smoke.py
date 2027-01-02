#!/usr/bin/env python3
import fcntl
import os
import pty
import select
import signal
import struct
import tempfile
import termios
import time
import unittest
from pathlib import Path


SCRIPT = Path(__file__).resolve().parents[1] / "bin" / "klyro"


def read_until(master, output, marker, timeout=5):
    deadline = time.monotonic() + timeout
    while marker not in output and time.monotonic() < deadline:
        ready, _, _ = select.select([master], [], [], 0.1)
        if ready:
            try:
                output.extend(os.read(master, 8192))
            except OSError:
                break
    return marker in output


class KlyroTerminalUiSmokeTest(unittest.TestCase):
    def test_arrow_navigation_and_quit(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            fake_bin = Path(temp_dir)
            (fake_bin / "systemctl").write_text(
                "#!/bin/sh\n"
                "if [ \"$1\" = is-active ]; then echo active; fi\n"
                "exit 0\n",
                encoding="utf-8",
            )
            (fake_bin / "curl").write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
            for command in ("systemctl", "curl"):
                (fake_bin / command).chmod(0o755)

            env = os.environ.copy()
            env["PATH"] = f"{fake_bin}{os.pathsep}{env['PATH']}"
            env["COLUMNS"] = "80"
            pid, master = pty.fork()
            if pid == 0:
                os.execve(str(SCRIPT), [str(SCRIPT)], env)

            output = bytearray()
            status = None
            try:
                fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 80, 0, 0))
                self.assertTrue(read_until(master, output, b"KLYRO SERVER CONSOLE"))
                os.write(master, b"\x1b[B")
                self.assertTrue(read_until(master, output, b">   Start Klyro service"))
                os.write(master, b"q")

                deadline = time.monotonic() + 5
                while status is None and time.monotonic() < deadline:
                    waited, child_status = os.waitpid(pid, os.WNOHANG)
                    if waited == pid:
                        status = child_status
                    else:
                        time.sleep(0.05)
                self.assertIsNotNone(status, "dashboard did not exit after q")
                self.assertEqual(os.waitstatus_to_exitcode(status), 0)
            finally:
                if status is None:
                    try:
                        os.kill(pid, signal.SIGTERM)
                    except ProcessLookupError:
                        pass
                    os.waitpid(pid, 0)
                os.close(master)


if __name__ == "__main__":
    unittest.main()
