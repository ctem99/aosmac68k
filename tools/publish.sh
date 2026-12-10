#!/bin/bash
# Publish bugs to the public repo (github.com/ctem99/aosmac68k) as its main branch.
#
# The public history is bugs's history filtered by git filter-repo: without the working files
# (PLAN.md, NEXT.md, LATER.md, LANGUAGE.md, .claude/, analysis/, logs/) and without bench/q800-*,
# whose first commit held a Kickstart image; the Makefile's old AMIGA_PART default under /Users/<name>/
# becomes $(HOME)/ as it is now. filter-repo gives the same commits for the same input,
# so each run extends the previous one and the push is a fast-forward.
#
#   tools/publish.sh          filter and check only; prints what a push would send
#   tools/publish.sh --push   the same, then push (needs `gh auth login` and `gh auth setup-git`)
set -euo pipefail

REMOTE=https://github.com/ctem99/aosmac68k.git
root=$(git -C "$(dirname "$0")/.." rev-parse --show-toplevel)
work=${TMPDIR:-/tmp}/aosmac68k-publish
rm -rf "$work"
git clone -q --no-local --single-branch --branch bugs "$root" "$work"
cd "$work"
git remote remove origin
printf '%s\n' 'literal:$(HOME)/==>$(HOME)/' > "$work.replace"
git filter-repo --quiet --force --refs bugs --replace-text "$work.replace" --invert-paths \
    --path PLAN.md --path NEXT.md --path LATER.md --path LANGUAGE.md \
    --path .claude/ --path analysis/ --path logs/ --path-glob 'bench/q800-*'
git reflog expire --expire=now --all && git gc -q --prune=now

# Check: no ROM images anywhere in the filtered history (Kickstart's and the Mac ROM's own strings).
bad=$(git rev-list --objects bugs | git cat-file --batch-check='%(objecttype) %(objectname) %(objectsize) %(rest)' |
    awk '$1 == "blob" && $3 >= 65536 { print $2, $4 }' | while read -r id path; do
        if git cat-file -p "$id" | LC_ALL=C grep -aqE 'AMIGA ROM Operating System|Copyright.*Apple Computer'; then
            echo "$path"
        fi
    done)
if [ -n "$bad" ]; then echo "ROM image in the history, not published:"; echo "$bad"; exit 1; fi

echo "commits: $(git rev-list --count bugs), head $(git rev-parse --short bugs) ($(git log -1 --format=%s bugs | cut -c1-60))"
echo "files: $(git ls-tree -r --name-only bugs | wc -l | tr -d ' ')"
if [ "${1:-}" = --push ]; then
    git push "$REMOTE" bugs:main
else
    echo "not pushed (tools/publish.sh --push)"
fi
