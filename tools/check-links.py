#!/usr/bin/env python3
"""Check every external link in the book, including the #section part.

A hardware claim is only as good as the page behind it, so a psx-spx link
whose section has been renamed fails the build.
"""

import pathlib
import re
import sys
import time
import urllib.request

# Any address in the text, whatever Markdown syntax makes it a link.
LINK = re.compile(r"https?://(?:[^()\s<>\"`]|\([^()\s]*\))+")
OURS = "https://github.com/ps1dev/learn/"


def fetch(url):
    request = urllib.request.Request(url, headers={"User-Agent": "learn-link-check"})
    for attempt in range(4):
        try:
            with urllib.request.urlopen(request, timeout=30) as reply:
                return reply.read().decode("utf-8", "replace"), None
        except OSError as error:
            failure = error
            if getattr(error, "code", None) == 404:
                break
            time.sleep(3 * (attempt + 1))
    return None, failure


def main():
    links = {}
    texts = [*pathlib.Path("book").rglob("*.md"), *pathlib.Path("i18n").rglob("*.md")]
    for page in sorted(texts):
        for url in LINK.findall(page.read_text()):
            links.setdefault(url.rstrip(".,;:"), set()).add(str(page))
    pages, bad = {}, 0
    for url in sorted(links):
        address, _, anchor = url.partition("#")
        # New files of ours only exist on GitHub after the merge.
        if address.startswith(OURS):
            local = re.match(re.escape(OURS) + r"(?:tree|blob)/main/(.*)", address)
            if local and not pathlib.Path(local[1]).exists():
                print(f"MISSING FILE {url} in {', '.join(links[url])}")
                bad += 1
            continue
        if address not in pages:
            pages[address] = fetch(address)
        text, failure = pages[address]
        problem = None
        if text is None:
            problem = f"UNREACHABLE ({failure})"
        elif anchor and not re.search(rf"""(?<![\w-])id=["']?{re.escape(anchor)}["'\s>]""", text):
            problem = "NO SUCH SECTION"
        if problem:
            print(f"{problem} {url} in {', '.join(links[url])}")
            bad += 1
    print(f"{len(links)} links checked, {bad} bad")
    if not links:
        return 1
    return 1 if bad else 0


sys.exit(main())
