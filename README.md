# learn

Programming the PlayStation with modern C++ and [psyqo](https://github.com/pcsx-redux/nugget/tree/main/psyqo), one piece of the machine per chapter.

Each chapter explains what the hardware does, then builds a small runnable example on top of psyqo. Hardware facts cite [psx-spx](https://psx-spx.consoledev.net/dev/) or a measurement on real hardware. For the same ground without an SDK, read [ps1-bare-metal](https://github.com/spicyjpeg/ps1-bare-metal).

Read it at https://learn.consoledev.net. All twelve chapters are written. [OUTLINE.md](OUTLINE.md) says what each one covers.

## Working on the book

```
pip install -r requirements.txt
mkdocs serve
```

The text is in `book/`, the programs in `examples/`, the drawings in `diagrams/`. Code shown in a chapter is included from the example it belongs to. `tools/check-links.py` checks every external link and its section, `ci/run-examples.sh` boots every example in PCSX-Redux, and `tools/screenshot.sh` takes a picture of one.

In an editor, clangd works without setting anything up: `compile_flags.txt` and `.clangd` have the flags. It needs the submodules, `mipsel-none-elf-g++` on `PATH` (a link to `mipsel-linux-gnu-g++` with that name will do), and an editor that passes `--query-driver=**/mipsel-*-g*` to clangd, as `.vscode/` does. `make -C examples/loader` generates a header that example includes.

## Translations

English is the reference. A translation is a second MkDocs site built from `mkdocs.<language>.yml` into `site/<language>/`:

```
mkdocs build && mkdocs build -f mkdocs.es.yml
```

`i18n/<language>/book/` holds the translated pages, under the file names of the English ones, and `diagrams/` beside it the drawings that carry words. Links to a page that isn't translated yet go to the English page. Each page names in its front matter the English commit it was made from (`translated_from`) and the GitHub address of the native reader who reviewed it (`native_reader`, `pending` until then); the page shows a notice when it waits for a review or when the English text has changed. `python i18n/translation.py` lists the state of every page. Read the glossary first: [Spanish](i18n/es/GLOSSARY.md).
