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
