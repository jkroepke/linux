#!/bin/sh
# Merges the newest stable release of the series of this branch (v7.3.12 into
# tabernetes/7.3-wasm) into HEAD. Does nothing when HEAD has it. A conflict
# fails: resolve it by hand and push the merge.
#
# It works in a shallow clone: it only fetches the history between the
# release that HEAD has and the new one.
set -eu
upstream=${UPSTREAM:-https://github.com/gregkh/linux.git}

have=$(make -s kernelversion)
series=${have%.*}
# The first release of a series is 7.4.0 in the Makefile and v7.4 as a tag.
base=v${have%.0}
new=$(git ls-remote --tags --refs "$upstream" "v$series.*" | sed 's#.*refs/tags/##' \
  | grep -xE "v$series\.[0-9]+" | sort -V | tail -n 1) || true
if [ -z "$new" ] || [ "$new" = "$base" ]; then
  echo "$base is the newest release of $series"
  exit 0
fi

echo "merging $new into $base"
git fetch -q --no-tags --shallow-exclude="$base" "$upstream" "refs/tags/$new:refs/tags/$new"
# One more commit, $base itself: the merge base.
git fetch -q --no-tags --deepen=1 "$upstream" "refs/tags/$new"
base_commit=$(git ls-remote "$upstream" "refs/tags/$base^{}" | cut -f 1)
git merge-base --is-ancestor "$base_commit" "$new"

# HEAD may be a clone without history, so git cannot find the merge base: it
# is $base, by the version in the Makefile.
if ! tree=$(git merge-tree --write-tree --name-only --merge-base="$base_commit" HEAD "$new"); then
  echo "$tree" | tail -n +2
  echo "$new conflicts with the patches of this branch, merge it by hand" >&2
  exit 1
fi
git reset -q --hard "$(git commit-tree -p HEAD -p "$new^{commit}" -m "Merge Linux $new" \
  -m "Signed-off-by: $(git config user.name) <$(git config user.email)>" "$tree")"
