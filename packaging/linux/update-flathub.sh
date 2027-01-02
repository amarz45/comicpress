#!/usr/bin/env bash
# Usage: packaging/linux/update-flathub.sh v1.4.0
set -euo pipefail

tag=$1
cd "$(git rev-parse --show-toplevel)"
flathub=${2:-../io.github.amarz45.comicpress}
manifest=$flathub/io.github.amarz45.Comicpress.yml
commit=$(git rev-parse --verify "$tag^{commit}")

# Copy the manifest, patches and pdfium.pc as they were at the tag.
rm -rf "$flathub/patches"
git archive "$tag:packaging/linux/flathub" | tar -x -C "$flathub"

# Build the release instead of the working copy.
sed -i '/^  - name: comicpress$/,$ { /^    sources:$/,$d }' "$manifest"
cat >> "$manifest" <<EOF
    sources:
      - type: git
        url: https://github.com/amarz45/comicpress.git
        tag: $tag
        commit: $commit
EOF

git -C "$flathub" add -A
git -C "$flathub" diff --cached
