#!/usr/bin/env bash
# Puts a build on the release for the version in plugin/CMakeLists.txt (tag v<version>), creating that release
# the first time with its CHANGELOG section and the install notes. Each version gets its own release, so a
# release only ever shows its own downloads.
# usage: publish-release.sh <zip file>
set -euo pipefail
VER=$(grep -o 'project(Moonlick VERSION [0-9.]*' plugin/CMakeLists.txt | awk '{print $NF}')
[ -n "$VER" ] || { echo 'could not read the version'; exit 1; }
TAG="v$VER"
if ! gh release view "$TAG" >/dev/null 2>&1; then
  # this version's section of the changelog, then how to install
  awk -v h="## v$VER" '/^## / { if (on) exit; on = ($0 == h || index($0, h " ") == 1); next } on' CHANGELOG.md > notes.md
  printf '\n' >> notes.md
  cat docs/release-notes-install.md >> notes.md
  gh release create "$TAG" --title "Moonlick $TAG" --notes-file notes.md --target "$GITHUB_SHA" --latest \
    || gh release view "$TAG" >/dev/null   # the other platform's build may have created it a moment ago
fi
gh release upload "$TAG" "$1" --clobber
echo "Uploaded $1 to $TAG"
