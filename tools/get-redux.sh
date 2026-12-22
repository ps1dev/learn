#!/bin/bash
# Put the browser build of PCSX-Redux next to the pages, in <site>/redux/.
#
#   tools/get-redux.sh <site>
#
# It has to come from the same origin as the book: an emulator in a frame
# needs SharedArrayBuffer, and browsers block a frame from another origin
# that doesn't send the cross-origin isolation headers itself.

set -eu
out=${1:?usage: $0 <site>}/redux
from=https://tools.psx.dev/redux
mkdir -p "$out"
for file in enable-threads.js favicon.ico pcsx-redux.js pcsx-redux.wasm pcsx-redux.data; do
    curl -sSf --retry 5 -o "$out/$file" "$from/$file"
done
curl -sSf --retry 5 -o "$out/index.html" "$from/"

# With ?embed in the address, show the screen and nothing else.
python3 - "$out/index.html" <<'PY'
import sys

path = sys.argv[1]
page = open(path).read()
style = """<style>
      .embed body, .embed main { margin: 0; padding: 0; max-width: none; background: #000; }
      .embed main > :not(.frame, #status, progress) { display: none; }
      .embed #status { padding: 0 .8rem; }
      .embed .frame { border: 0; }
      .embed canvas.emscripten { width: 100% !important; height: auto !important; }
    </style>
    <script>
      if (new URLSearchParams(location.search).has('embed')) document.documentElement.classList.add('embed');
    </script>
  </head>"""
assert page.count("</head>") == 1 and 'class="frame"' in page and 'id="status"' in page
open(path, "w").write(page.replace("</head>", style))
PY
du -sh "$out"
