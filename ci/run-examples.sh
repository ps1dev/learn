#!/bin/bash
# Boot every example in PCSX-Redux and grade each on its BOOK-PASS line,
# never on the absence of a failure.
#
#   ci/run-examples.sh <pcsx-redux or its AppRun> <openbios.bin>
#
# Run from the repository root after building the examples with
# BOOK_CI=true. Every examples/*/ directory needs a ci-pass file: the regular
# expression its success line has to match. An optional ci-flags file holds
# extra PCSX-Redux arguments, with paths relative to the repository root.

set -u

if [ -z "${DISPLAY:-}" ]; then
    exec xvfb-run -a "$0" "$@"
fi

EMU=${1:?usage: $0 <pcsx-redux> <openbios.bin>}
BIOS=${2:?usage: $0 <pcsx-redux> <openbios.bin>}
TIMEOUT=${TIMEOUT:-60}

fail=0
passed=0
LOGS=$(mktemp -d)
for d in examples/*/; do
    name=$(basename "$d")
    if [ ! -s "$d/ci-pass" ]; then
        echo "UNLISTED: examples/$name has no ci-pass file"
        fail=1
        continue
    fi
    token=$(head -1 "$d/ci-pass")
    flags=()
    [ -f "$d/ci-flags" ] && read -r -a flags < "$d/ci-flags"
    exe="examples/$name/$name.ps-exe"
    if [ ! -f "$exe" ]; then
        echo "MISSING: $exe was not built"
        fail=1
        continue
    fi
    log="$LOGS/$name.log"
    home="$LOGS/home-$name"
    mkdir -p "$home"
    HOME="$home" XDG_CONFIG_HOME="$home/.config" timeout -k 10 "$TIMEOUT" "$EMU" -no-ui -run -stdout -testmode \
        -interpreter -bios "$BIOS" "${flags[@]}" -loadexe "$exe" > "$log" 2>&1
    rc=$?
    line=$(sed 's/\x1b\[[0-9;]*m//g' "$log" | tr -d '\r' | grep -aE "$token" | tail -1)
    if [ $rc -eq 0 ] && [ -n "$line" ]; then
        echo "PASS $name: $line"
        passed=$((passed + 1))
    else
        echo "FAIL $name: exit $rc, no success line"
        sed 's/\x1b\[[0-9;]*m//g' "$log" | tail -40 | sed 's/^/    /'
        fail=1
    fi
done

echo "$passed example(s) passed"
[ $passed -gt 0 ] || fail=1
exit $fail
