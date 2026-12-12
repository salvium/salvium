#!/usr/bin/env python3

import pathlib
import subprocess
import sys
import tempfile


def main() -> int:
    daemon = pathlib.Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="salvium-fixed-difficulty-") as temporary:
        root = pathlib.Path(temporary)
        config = root / "empty.conf"
        config.write_text("", encoding="utf-8")
        log = root / "salviumd.log"
        completed = subprocess.run(
            [
                str(daemon),
                "--config-file", str(config),
                "--data-dir", str(root / "data"),
                "--log-file", str(log),
                "--offline",
                "--non-interactive",
                "--no-igd",
                "--check-updates", "disabled",
                "--fixed-difficulty", "1",
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=30,
            check=False,
        )
        logged = log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
        output = completed.stdout + logged
        expected = "--fixed-difficulty is restricted to --regtest and internal fakechain tests"
        if completed.returncode == 0 or expected not in output:
            raise AssertionError("production fixed-difficulty rejection failed:\n" + output[-4000:])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
