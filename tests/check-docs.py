#!/usr/bin/env python3
"""Check repository Markdown links and, optionally, the built SDK handbook."""

import argparse
from functools import lru_cache
from html.parser import HTMLParser
from pathlib import Path
import re
import subprocess
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parents[1]
HTML = ROOT / "doc/reference/html"
MANUAL = ROOT / "doc/manual"
CONTENTS = ROOT / "doc/README.md"


def markdown(text):
    """Ignore fenced examples when reading headings and inline links."""
    return re.sub(r'^(```|~~~).*?^\1[ \t]*$', '', text, flags=re.M | re.S)


@lru_cache(maxsize=None)
def headings(path):
    body = markdown(path.read_text(encoding="utf-8"))
    names = set()
    for heading in re.findall(r'^#{1,6}\s+(.+)$', body, re.M):
        slug = re.sub(r'[^\w -]', '', heading.strip().lower()).replace(' ', '-')
        name = slug
        n = 0
        while name in names:
            n += 1
            name = f'{slug}-{n}'
        names.add(name)
    return names


class Page(HTMLParser):
    def __init__(self, path):
        super().__init__()
        self.ids = set()
        self.links = []
        self.feed(path.read_text(encoding="utf-8"))
        self.close()

    def handle_starttag(self, tag, attrs):
        for key, value in attrs:
            if key in ('id', 'name') and value:
                self.ids.add(value)
            if tag == 'a' and key == 'href' and value:
                self.links.append(value)


@lru_cache(maxsize=None)
def page(path):
    return Page(path)


def check(source, links, anchors):
    errors = []
    for url in links:
        parts = urlsplit(url)
        if parts.scheme or parts.netloc:
            continue
        dest = (source.parent / unquote(parts.path)).resolve() if parts.path else source
        fragment = unquote(parts.fragment)
        if not dest.exists() or (fragment and dest.suffix == source.suffix
                                 and fragment not in anchors(dest)):
            errors.append(f'{source.relative_to(ROOT)} -> {url}')
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--html', action='store_true', help='also check gmake docs output')
    args = parser.parse_args()
    files = subprocess.check_output(
        ['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard', '*.md'],
        cwd=ROOT).decode().strip('\0').split('\0')
    errors = []
    total = 0
    for name in files:
        source = ROOT / name
        if not source.is_file():
            continue
        text = markdown(source.read_text(encoding="utf-8"))
        links = re.findall(r'\[[^\]\n]+\]\(\s*<?([^()\s<>]+)>?(?: "[^"]*")?\)', text)
        errors.extend(check(source, links, headings))
        total += 1
    contents = CONTENTS.read_text(encoding="utf-8")
    chapters = sorted(MANUAL.glob('*.md'))
    for chapter in chapters:
        if f'(manual/{chapter.name})' not in contents:
            errors.append(f'Chapter missing from contents: {chapter.name}')
    examples = ROOT / 'examples/dreamcast'
    catalog = (examples / 'readme.md').read_text(encoding='utf-8')
    builds = subprocess.check_output(
        ['git', 'ls-files', '--cached', '--others', '--exclude-standard',
         'examples/dreamcast/*Makefile'], cwd=ROOT,
        encoding='utf-8').splitlines()
    entries = dict(re.findall(r'^ *- \[.*?\]\(([^)]+)/\)(.*)$', catalog, re.M))
    for name in builds:
        directory = (ROOT / name).parent.relative_to(examples)
        if ' — ' not in entries.get(str(directory), ''):
            errors.append(f'Example missing a catalog description: {directory}')
    print(f'Checked {total} Markdown files, {len(chapters)} chapters and '
          f'{len(builds)} example directories')

    if args.html:
        index = HTML / 'index.html'
        if not index.exists():
            parser.error('Run gmake docs first')
        pages = [index, HTML / 'troubleshooting.html', HTML / 'licensing.html',
                 HTML / 'addons_catalog.html', HTML / 'example_catalog.html',
                 HTML / 'drop_in_examples.html',
                 HTML / 'utility_catalog.html', HTML / 'sdk_tests.html']
        pages.extend(HTML / f'manual_{chapter.stem}.html' for chapter in chapters)
        for pattern in ('lib*/README.md', 'libKOSdec/lib*/README.md'):
            pages.extend(HTML / f'addon_{p.parent.name}.html'
                         for p in (ROOT / 'addons').glob(pattern))
        for source in pages:
            if not source.exists():
                errors.append(f'Missing generated page: {source.name}')
                continue
            if source.name.startswith('manual_') and source.name not in page(index).links:
                errors.append(f'Chapter missing from HTML contents: {source.name}')
            errors.extend(check(source, page(source).links, lambda p: page(p).ids))
        print(f'Checked {len(pages)} generated handbook pages')

    if errors:
        raise SystemExit('\n'.join(sorted(set(errors))))


if __name__ == '__main__':
    main()
