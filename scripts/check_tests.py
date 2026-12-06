#!/usr/bin/env python3
"""Fail when a compiler change has no regression test in the chapter's test file.

Two rules, checked against the working tree (committed and uncommitted work):
  * tests/ holds only chNN_regressions.py, one file per book chapter;
  * a change to main.c comes with a change to some tests/chNN_regressions.py.
The change is measured from the merge base with origin/main, or from HEAD when
there is no origin/main. Set NO_TEST_REASON="..." for a change that does not
alter behavior (a refactor, a comment).
"""
from pathlib import Path
import os
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
CHAPTER_FILE = re.compile(r'^ch\d\d_regressions\.py$')
WHERE = ('Put the tests in tests/chNN_regressions.py for the chapter the feature belongs to '
         '(#include and structs: ch18, characters and strings: ch16) and run the compiler '
         'through its CLI, like the existing tests there.')


def git(*args):
    r = subprocess.run(['git', *args], cwd=ROOT, capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else None


def changed_files():
    base = None
    if git('rev-parse', '--verify', '-q', 'origin/main'):
        base = (git('merge-base', 'HEAD', 'origin/main') or '').strip() or None
    tracked = git('diff', '--name-only', base or 'HEAD') or ''
    untracked = git('ls-files', '--others', '--exclude-standard') or ''
    return set(tracked.split()) | set(untracked.split())


def main():
    errors = []
    for p in sorted((ROOT / 'tests').iterdir()):
        if p.name == '__pycache__':
            continue
        if not CHAPTER_FILE.match(p.name):
            errors.append(f'tests/{p.name}: tests/ holds only chNN_regressions.py. {WHERE} '
                          'Do not add a new test file or widen the Makefile wildcard.')
    changed = changed_files()
    tests_changed = any(f.startswith('tests/') and CHAPTER_FILE.match(f[6:]) for f in changed)
    if 'main.c' in changed and not tests_changed and not os.environ.get('NO_TEST_REASON'):
        errors.append(f'main.c changed but no tests/chNN_regressions.py did. {WHERE} '
                      'If the change does not alter behavior, rerun with NO_TEST_REASON="<why>".')
    for e in errors:
        print(e, file=sys.stderr)
    return 1 if errors else 0


if __name__ == '__main__':
    sys.exit(main())
