#!/usr/bin/env python3
"""Checks links and pictures of the documentation, and links to it from the web interface."""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
DOCS = ROOT / "docs"
errors = []


def anchors(path):
    res = set()
    for title in re.findall(r"^#+ (.+)$", path.read_text(), re.M):
        # The same as GitHub does.
        title = re.sub(r"[^\w\- ]", "", title.strip().lower())
        res.add(title.replace(" ", "-"))
    return res


def check(src, target):
    name, _, anchor = target.partition("#")
    path = (src.parent / name).resolve() if name else src
    if not path.exists():
        errors.append(f"{src.relative_to(ROOT)}: {target} does not exist")
    elif anchor and path.suffix == ".md" and anchor not in anchors(path):
        errors.append(f"{src.relative_to(ROOT)}: no section {target}")
    return path


pages = sorted(DOCS.glob("*.md")) + [ROOT / "README.md"]
used = set()
for page in pages:
    for target in re.findall(r"\]\(([^)\s]+)\)", page.read_text()):
        if not re.match(r"[a-z]+:", target):
            used.add(check(page, target))
for image in (DOCS / "images").iterdir():
    if image.resolve() not in used:
        errors.append(f"{image.name} is not used")

# Links in the web interface: docURL(link), and the last value of groupHTML() and compSettings().
script = (ROOT / "fs_src" / "script.js").read_text()
links = set(re.findall(r'docURL\(\s*"([^"]+)"', script))
links |= set(re.findall(r'\],\s*"([a-z-]+(?:#[a-z-]+)?)",?\s*[\])]', script))
links |= set(re.findall(r'main, adv, "([a-z#-]+)"', script))
for link in sorted(links):
    page, _, anchor = link.partition("#")
    check(DOCS / "README.md", f"{page}.md" + (f"#{anchor}" if anchor else ""))
if len(links) < 15:
    errors.append(f"Only {len(links)} links found in script.js: {sorted(links)}")
if "/wiki" in script:
    errors.append("script.js has a link to a wiki")

print("\n".join(errors) or f"PASS {len(pages)} pages, {len(links)} links from the web interface")
sys.exit(1 if errors else 0)
