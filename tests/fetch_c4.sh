#!/bin/sh
set -eu

output=${1:-build/c4.c}
tmp="${output}.tmp.$$"

if ! command -v gh >/dev/null 2>&1; then
    echo "fetch-c4: gh is required" >&2
    exit 1
fi

mkdir -p "$(dirname "$output")"
trap 'rm -f "$tmp"' EXIT HUP INT TERM

gh api repos/rswier/c4/contents/c4.c --jq .content |
    base64 --decode >"$tmp"
mv "$tmp" "$output"
echo "fetched $output"
