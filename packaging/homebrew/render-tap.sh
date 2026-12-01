#!/bin/sh
# Usage: render-tap.sh <tap-dir> [<sums-dir>]
# Rewrites the tap from the published stable releases: Formula/signals.rb for the newest one,
# Formula/signals@MAJOR.MINOR.rb for the newest patch of every MAJOR.MINOR, and README.md.
# With <sums-dir>, each release is a file <tag>.sums there instead of a download (for tests).
set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "usage: render-tap.sh <tap-dir> [<sums-dir>]" >&2
    exit 2
fi
tap=$1
sums_dir=${2:-}
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

if [ -n "$sums_dir" ]; then
    tags=$(ls "$sums_dir" | sed -n 's/\.sums$//p')
else
    tags=$(gh release list --limit 1000 --exclude-drafts --exclude-pre-releases --json tagName --jq '.[].tagName')
fi
stable=$(printf '%s\n' $tags | grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$' | sed 's/^v//' | sort -t. -k1,1n -k2,2n -k3,3n | sed 's/^/v/')
if [ -z "$stable" ]; then
    echo "no stable releases" >&2
    exit 1
fi

mkdir -p "$tap/Formula"
rm -f "$tap"/Formula/signals@*.rb
rows=""
newest=""
for tag in $stable; do
    if [ -n "$sums_dir" ]; then
        cp "$sums_dir/$tag.sums" "$work/$tag.sums"
    else
        gh release download "$tag" --pattern SHA256SUMS --output "$work/$tag.sums" --clobber
    fi
    minor=$(echo "${tag#v}" | cut -d. -f1-2)
    sh "$here/render-formula.sh" --versioned "$tag" "$work/$tag.sums" > "$tap/Formula/signals@$minor.rb"
    if grep -q "signals-$tag-macos-universal.tar.gz" "$work/$tag.sums"; then mac="Apple Silicon and Intel"; else mac="Apple Silicon only"; fi
    rows=$(printf '%s\n%s' "$(printf '| `signals@%s` | %s | %s |' "$minor" "${tag#v}" "$mac")" "$rows" | awk -v m="| \`signals@$minor\` |" 'index($0, m) != 1 || !seen++')
    newest=$tag
done
sh "$here/render-formula.sh" "$newest" "$work/$newest.sums" > "$tap/Formula/signals.rb"

ROWS=$rows NEWEST=${newest#v} LATEST_MINOR=$(echo "${newest#v}" | cut -d. -f1-2) awk '
    $0 == "@ROWS@" { print ENVIRON["ROWS"]; next }
    { gsub(/@NEWEST@/, ENVIRON["NEWEST"]); gsub(/@LATEST_MINOR@/, ENVIRON["LATEST_MINOR"]); print }
' "$here/tap-README.md.in" > "$tap/README.md"
