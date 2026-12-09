#!/bin/sh
# Import a hundekraft source release onto the `hundekraft` branch, unchanged, and tag it hundekraft-VERSION.
# Usage: scripts/import-hundekraft.sh VERSION      (for example 3.4)
# Then merge it into your work: git merge hundekraft-VERSION
set -eu

VER=${1:?usage: scripts/import-hundekraft.sh VERSION (for example 3.4)}
NAME="hundekraft-$VER-source"
URL="https://hundekraft.github.io/op1-workshop/source"
TAG="hundekraft-$VER"

TOP=$(git rev-parse --show-toplevel)
cd "$TOP"
if git rev-parse -q --verify "refs/tags/$TAG" >/dev/null; then
    echo "tag $TAG already exists" >&2; exit 1
fi

TMP=$(mktemp -d)
WT="$TMP/wt"
cleanup() { git -C "$TOP" worktree remove --force "$WT" 2>/dev/null || true; rm -rf "$TMP"; }
trap cleanup EXIT

curl -fsSL -o "$TMP/$NAME.tar.gz" "$URL/$NAME.tar.gz"
curl -fsSL -o "$TMP/$NAME.tar.gz.sha256" "$URL/$NAME.tar.gz.sha256"
want=$(awk '{print $1}' "$TMP/$NAME.tar.gz.sha256")
got=$(shasum -a 256 "$TMP/$NAME.tar.gz" | awk '{print $1}')
if [ "$want" != "$got" ]; then
    echo "SHA-256 mismatch: got $got, the release lists $want" >&2; exit 1
fi

# Every entry under NAME/, no absolute or .. paths, regular files and folders only.
if tar tzf "$TMP/$NAME.tar.gz" | grep -v "^$NAME/" | grep -q .; then
    echo "archive has entries outside $NAME/" >&2; exit 1
fi
if tar tzf "$TMP/$NAME.tar.gz" | grep -qE '(^|/)\.\.(/|$)'; then
    echo "archive has .. paths" >&2; exit 1
fi
if tar tzvf "$TMP/$NAME.tar.gz" | grep -qvE '^[-d]'; then
    echo "archive has links or special files" >&2; exit 1
fi

git worktree add -q "$WT" hundekraft
find "$WT" -mindepth 1 -maxdepth 1 ! -name .git -exec rm -rf {} +
tar xzf "$TMP/$NAME.tar.gz" -C "$WT" --strip-components=1
git -C "$WT" add -A -f     # -f: the release's own .gitignore must not drop any shipped file
if git -C "$WT" diff --cached --quiet; then
    echo "hundekraft $VER is identical to the current hundekraft branch; nothing imported" >&2; exit 1
fi
git -C "$WT" commit -q -m "hundekraft $VER source

Unpacked from $NAME.tar.gz ($URL/), unchanged.
SHA-256 $got"
git -C "$WT" tag -a "$TAG" -m "hundekraft $VER source, unchanged"

echo "imported $TAG on branch hundekraft ($(git rev-parse --short "$TAG"))"
echo "next: git merge $TAG"
