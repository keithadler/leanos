#!/usr/bin/env python3
"""A card for a test: tools/mksd.py's, with the shell and its commands on it as well (as on the
tests' own card, `make test-shell-spec`).

Usage: mkcard.py [--shell-first] CARD.img [NAME=FILE ...]    (--shell-first: sh, bin/ and apps/ stand
before the files given, so that what a test makes later follows its own files in Files' list)
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def shell_spec():
    return subprocess.run(["make", "-s", "test-shell-spec"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split()


if __name__ == "__main__":
    first = sys.argv[1] == "--shell-first"
    card, *files = sys.argv[1 + first:]
    given = {a.split("=", 1)[0] for a in files}
    spec = [s for s in shell_spec() if s.split("=", 1)[0] not in given]
    spec = [*spec, "apps/sh/made=" + os.path.join(ROOT, "test", "shrc"), *files] if first else [*files, *spec]
    sys.exit(subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mksd.py"), card, *spec]).returncode)
