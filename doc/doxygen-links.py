"""Feed the handbook to Doxygen as a single ordered set of named pages.

GitHub reads the same Markdown directly. Keep cross-references to manuals and
public headers local in HTML. Link examples and other source files to the fork.
"""

from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
SOURCE = "https://github.com/restricted-628/KOS-Experimental"
LINK = re.compile(r'\[([^\]\n]+)\]\(\s*([^)\s]+)\)')


def pages():
    yield Path("doc/README.md"), "index"
    for chapter in sorted((ROOT / "doc/manual").glob("*.md")):
        yield chapter.relative_to(ROOT), "manual_" + chapter.stem
    yield Path("doc/FAQ.md"), "troubleshooting"
    yield Path("doc/LICENSE.md"), "licensing"
    yield Path("addons/readme.md"), "addons_catalog"
    yield Path("examples/dreamcast/readme.md"), "example_catalog"
    yield Path("examples/dreamcast/drop-in/README.md"), "drop_in_examples"
    yield Path("utils/readme.md"), "utility_catalog"
    yield Path("tests/README.md"), "sdk_tests"
    for pattern in ("lib*/README.md", "libkosdec/lib*/README.md"):
        for guide in sorted((ROOT / "addons").glob(pattern)):
            yield guide.relative_to(ROOT), "addon_" + guide.parent.name


def render(path, name, index):
    def link(match):
        label, url = match.groups()
        if ':' in url:
            return match.group()
        src, _, anchor = url.partition('#')
        target = (page.parent / src).resolve() if src else page
        relative = target.relative_to(ROOT)
        if relative in index:
            return f'@ref {anchor or index[relative]} "{label}"'
        if relative.suffix == '.h' and 'include' in relative.parts:
            return f'@ref {relative} "{label}"'
        kind = "tree" if target.is_dir() else "blob"
        fragment = '#' + anchor if anchor else ''
        return f'[{label}]({SOURCE}/{kind}/master/{relative}{fragment})'

    page = ROOT / path
    title, body = page.read_text(encoding="utf-8").split("\n", 1)
    command = "@mainpage" if name == "index" else "@page " + name
    print(command, title.lstrip("# "))
    print(LINK.sub(link, body))


if __name__ == "__main__":
    index = dict(pages())
    for path, name in index.items():
        render(path, name, index)
