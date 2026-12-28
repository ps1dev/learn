#!/usr/bin/env python3
"""The translated books: a MkDocs hook, and a report of what fell behind.

    python3 i18n/translation.py

English is the reference. A translated page has the file name of its English
page and says in its front matter which commit of the English text it was made
from, and whether a native reader has been through it:

    translated_from: 58d7080
    native_reader: pending

(or the GitHub address of the reader, https://github.com/<name>, afterwards.)

As a hook of mkdocs.<language>.yml this file takes the images, styles and
scripts from the English book, sends links to pages that are not translated
yet to the English ones, and tells the reader of a page when nobody has
reviewed it or when the English page has changed since.
"""

import os
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
ENGLISH = ROOT / "book"
SHARED = ("css", "img", "js")
LINK = re.compile(r"\]\((?P<page>[\w-]+)\.md(?P<anchor>#[^)\s]*)?\)(?P<attributes>\{)?")
DRAWING = re.compile(r'--8<-- "([\w-]+\.svg)"')
COMMITS = "https://github.com/ps1dev/learn/commits/main/"


def reviewed(name, meta):
    """Whether a native reader has been through the page; a typo is an error."""
    reader = str(meta.get("native_reader", ""))
    if reader == "pending":
        return False
    if re.fullmatch(r"https://github\.com/[\w-]+", reader):
        return True
    raise SystemExit(f"{name}: native_reader is '{reader}', not 'pending' or https://github.com/<name>")


def git(*arguments):
    return subprocess.run(["git", "-C", str(ROOT), *arguments], capture_output=True, text=True)


def drawings(name):
    return DRAWING.findall((ENGLISH / name).read_text())


def changed_since(name, commit):
    """The English files behind a page that are different from that commit."""
    commit = str(commit)
    if git("cat-file", "-e", commit + "^{commit}").returncode:
        raise SystemExit(f"{name}: there is no commit {commit} here (a shallow clone has no history)")
    sources = [f"book/{name}"] + [f"diagrams/{drawing}" for drawing in drawings(name)]
    diff = git("diff", "--name-only", commit, "--", *sources)
    if diff.returncode:
        raise SystemExit(diff.stderr)
    return diff.stdout.split()


# The hook.


def on_config(config):
    language = pathlib.Path(config.docs_dir).parent
    paths = config.mdx_configs["pymdownx.snippets"]["base_path"]
    config.mdx_configs["pymdownx.snippets"]["base_path"] = [str(language / "diagrams"), *paths]

    in_english = config.extra["translation"]["in_english"]
    for entry in config.nav:
        for title, name in list(entry.items()):
            if not (pathlib.Path(config.docs_dir) / name).exists():
                del entry[title]
                entry[f"{title} {in_english}"] = f"/{pathlib.Path(name).stem}/"
    return config


def on_files(files, config):
    from mkdocs.structure.files import File

    for directory in SHARED:
        for path in sorted((ENGLISH / directory).rglob("*")):
            name = path.relative_to(ENGLISH).as_posix()
            if path.is_file() and files.get_file_from_path(name) is None:
                files.append(File(name, str(ENGLISH), config.site_dir, config.use_directory_urls))
    return files


def on_page_markdown(markdown, page, config, files):
    words = config.extra["translation"]
    name = page.file.src_uri

    def link(match):
        if files.get_file_from_path(match["page"] + ".md"):
            return match[0]
        if not (ENGLISH / (match["page"] + ".md")).exists():
            raise SystemExit(f"{name}: no page {match['page']}.md in any language")
        note = "" if match["attributes"] else f" {words['in_english']}"
        return f"](/{match['page']}/{match['anchor'] or ''}){note}{match['attributes'] or ''}"

    markdown = LINK.sub(link, markdown)

    english = "/" if name == "index.md" else f"/{name.removesuffix('.md')}/"
    notices = []
    if not reviewed(name, page.meta):
        notices.append(("note", words["pending"]))
    changed = changed_since(name, page.meta["translated_from"])
    if changed:
        notices.append(("warning", words["behind"]))
    text = ""
    for kind, notice in notices:
        body = notice["text"].format(english=english, page=name, changes=COMMITS + (changed or [""])[0])
        text += f'\n!!! {kind} "{notice["title"]}"\n\n    {body}\n'
    return re.sub(r"^# .*\n", lambda heading: heading[0] + text, markdown, count=1, flags=re.M)


# The report.


def front_matter(path):
    from mkdocs.utils.meta import get_data

    return get_data(path.read_text())[1]


def main():
    lines, broken = [], 0
    for language in sorted(path for path in (ROOT / "i18n").iterdir() if (path / "book").is_dir()):
        lines.append(f"## {language.name}\n")
        for english in sorted(ENGLISH.glob("*.md")):
            page = language / "book" / english.name
            if not page.exists():
                lines.append(f"- {english.name}: not translated")
                continue
            meta = front_matter(page)
            missing = [key for key in ("translated_from", "native_reader") if not meta.get(key)]
            if missing:
                lines.append(f"- {english.name}: BROKEN, no {' and no '.join(missing)} in the front matter")
                broken += 1
                continue
            state = []
            changed = changed_since(english.name, meta["translated_from"])
            if changed:
                state.append(f"BEHIND, {' and '.join(changed)} changed since {meta['translated_from']}")
                if "GITHUB_ACTIONS" in os.environ:
                    print(f"::warning file={page.relative_to(ROOT)}::{state[0]}")
            else:
                state.append("up to date")
            if not reviewed(page.relative_to(ROOT), meta):
                state.append("waiting for a native reader")
            left = [name for name in drawings(english.name) if not (language / "diagrams" / name).exists()]
            if left:
                state.append(f"drawings in English: {', '.join(left)}")
            lines.append(f"- {english.name}: {'; '.join(state)}")
        for page in sorted((language / "book").glob("*.md")):
            if not (ENGLISH / page.name).exists():
                lines.append(f"- {page.name}: BROKEN, there is no English page of that name")
                broken += 1
        lines.append("")
    report = "\n".join(lines)
    print(report)
    if summary := os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(summary, "a") as out:
            out.write("# Translations\n\n" + report)
    return 1 if broken or not lines else 0


if __name__ == "__main__":
    sys.exit(main())
