#!/bin/sh
# Build the site and push the result to the gh-pages branch, which GitHub Pages serves.
# This is not a workflow because the release contract allows exactly four of them.
set -eu
cd "$(dirname "$0")"
npm ci && npm run build
remote=$(git remote get-url origin)
name=$(git log -1 --format=%an) email=$(git log -1 --format=%ae) source=$(git rev-parse --short HEAD)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
git init -q -b gh-pages "$work"
if git fetch -q --depth 1 "$remote" gh-pages 2>/dev/null; then
  git -C "$work" fetch -q --depth 1 "$remote" gh-pages && git -C "$work" reset -q --soft FETCH_HEAD
fi
cp -R dist/. "$work"
git -C "$work" add -A
git -C "$work" -c user.name="$name" -c user.email="$email" commit -q -m "Publish site from $source"
git -C "$work" push "$remote" gh-pages
