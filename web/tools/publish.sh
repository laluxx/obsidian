#!/bin/sh
# Puts web/dist on the gh-pages branch of origin, as a single commit: the packed
# files are rebuilt from the sources, so their history would only be weight.
set -eu
root=$(git rev-parse --show-toplevel)
dist=$root/web/dist
[ -f "$dist/index.html" ] || { echo "nothing to publish: run 'make web' first" >&2; exit 1; }
old=$(git ls-remote origin refs/heads/gh-pages | cut -f1)
index=$(mktemp -u)
trap 'rm -f "$index"' EXIT
export GIT_INDEX_FILE="$index"
git -C "$root" --work-tree="$dist" add -A -f .
tree=$(git -C "$root" write-tree)
commit=$(git -C "$root" commit-tree "$tree" -m "Publish the web edition")
git -C "$root" push --force-with-lease="refs/heads/gh-pages:$old" origin "$commit:refs/heads/gh-pages"
echo "published $(git -C "$root" ls-tree -r "$tree" | wc -l) files"
