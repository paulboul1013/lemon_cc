#!/usr/bin/env python3
"""Fail when the docs name a file, commit or lemon_cc identifier that no longer exists.

Checks every Markdown file an agent or reader starts from (root *.md and any docs/*.md):
  * relative Markdown links and backticked repo paths must exist, unless git ignores
    them (local config such as docs/agents/plumb.md exists only in the main checkout);
  * backticked commit hashes must resolve in git;
  * backticked snake_case or UPPER_CASE identifiers under a heading that mentions
    lemon_cc must appear in main.c. Book pseudocode is not checked: names the same
    note also uses outside its lemon_cc sections (a deviation table citing the
    book's exp_result), generated label names such as loop_0, and other sections.
"""
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
TICK = re.compile(r'`([^`\n]+)`')
LINK = re.compile(r'\]\(([^)#\s]+)(?:#[^)]*)?\)')
PATH = re.compile(r'^(?:docs|tests|scripts)/[\w./*-]+$|^[\w-]+\.(?:md|c|py)$')
HASH = re.compile(r'^(?=[0-9a-f]*[a-f])(?=[0-9a-f]*\d)[0-9a-f]{7,40}$')
IDENT = re.compile(r'^[A-Za-z_]\w*_\w*$')
GENERATED = re.compile(r'_(?:\d+|N)$')  # emitted label names such as loop_0, switch_N
HEADING = re.compile(r'^(#{1,6}) (.*)')


def commit_exists(sha):
    return subprocess.run(['git', 'cat-file', '-e', sha + '^{commit}'], cwd=ROOT,
                          capture_output=True).returncode == 0


def book_words(lines):
    """Backticked words a note uses outside its lemon_cc sections: the book's names."""
    words, lemon_level, fenced = set(), None, False
    for line in lines:
        if line.startswith('```'):
            fenced = not fenced
            continue
        heading = None if fenced else HEADING.match(line)
        if heading:
            depth = len(heading.group(1))
            if lemon_level is not None and depth <= lemon_level:
                lemon_level = None
            if lemon_level is None and 'lemon_cc' in heading.group(2):
                lemon_level = depth
        elif lemon_level is None:
            words.update(re.findall(r'\w+', ' '.join(TICK.findall(line))))
    return words


def ignored(path):
    return subprocess.run(['git', 'check-ignore', '-q', path], cwd=ROOT).returncode == 0


def check(md, source_words):
    errors = []
    lines = md.read_text(encoding='utf-8').splitlines()
    known = source_words | book_words(lines)
    lemon_level = None  # heading depth of the enclosing lemon_cc section, if any
    fenced = False
    for n, line in enumerate(lines, 1):
        if line.startswith('```'):
            fenced = not fenced
            continue
        heading = None if fenced else HEADING.match(line)
        if heading:
            depth = len(heading.group(1))
            if lemon_level is not None and depth <= lemon_level:
                lemon_level = None
            if lemon_level is None and 'lemon_cc' in heading.group(2):
                lemon_level = depth
            continue
        where = f'{md.relative_to(ROOT)}:{n}'
        for target in LINK.findall(line):
            if '://' not in target and not (md.parent / target).exists():
                errors.append(f'{where}: link target {target} does not exist; fix the link or delete it')
        if fenced:
            continue
        for token in TICK.findall(line):
            if PATH.match(token) and '*' not in token and not (ROOT / token).exists() and not ignored(token):
                errors.append(f'{where}: path `{token}` does not exist; point at the real file or delete the sentence')
            elif HASH.match(token) and not commit_exists(token):
                errors.append(f'{where}: commit `{token}` is not in git history; cite a reachable commit or drop it')
            elif lemon_level is not None and IDENT.match(token) and not GENERATED.search(token) and token not in known:
                errors.append(f'{where}: `{token}` is described as lemon_cc code but main.c has no such name; '
                              'rename it to the current identifier or move it out of the lemon_cc section')
    return errors


def main():
    source_words = set(re.findall(r'\w+', (ROOT / 'main.c').read_text(encoding='utf-8')))
    docs = sorted(ROOT.glob('*.md')) + sorted((ROOT / 'docs').rglob('*.md'))
    errors = [e for md in docs for e in check(md, source_words)]
    print('\n'.join(errors) if errors else f'check_doc_refs: {len(docs)} files OK')
    return 1 if errors else 0


if __name__ == '__main__':
    sys.exit(main())
