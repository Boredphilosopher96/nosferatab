#!/usr/bin/env bash
# Makes the macOS references for the fixtures of this branch on GitHub's macOS runner, and puts them into
# harness/refs/macos-15-arm64 for you to commit. Run it on the branch of an open pull request, with
# everything committed and pushed. It waits for a scarce runner, so run it in the background.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
stop() { echo "macos-refs: $*" >&2; exit 1; }

refs=harness/refs/macos-15-arm64
branch=$(git symbolic-ref --short HEAD) || stop "check out the pull request's branch first"
head=$(git rev-parse HEAD)
[ -z "$(git status --porcelain -- harness)" ] || stop "commit your changes in harness first"
if node harness/runner/bin/harness.mjs stale --platform macos-15-arm64 > /dev/null; then
  echo "macos-refs: the references are up to date"
  exit 0
fi
repo=$(git remote get-url origin | sed -E 's#(\.git)?/?$##; s#.*[:/]([^/]+/[^/]+)$#\1#')
api="repos/$repo"
read -r number remote < <(gh api "$api/pulls?state=open&head=${repo%%/*}:$branch" -q '.[0] | "\(.number // "") \(.head.sha // "")"')
[ -n "$number" ] || stop "no open pull request for $branch"
[ "$remote" = "$head" ] || stop "push your commits first: the pull request is at ${remote:0:8}"

# The newest job for this commit. A run for another label leaves a skipped one.
job() {
  gh api "$api/commits/$head/check-runs?check_name=references&filter=all&per_page=100" \
    -q '[.check_runs[] | select(.conclusion != "skipped")] | max_by(.id) // empty | [.id, .status, .conclusion // "-"] | @tsv'
}
before=$(job | cut -f1)
gh api -X DELETE "$api/issues/$number/labels/references" --silent 2> /dev/null || true
gh api "$api/issues/$number/labels" -f 'labels[]=references' --silent
echo "macos-refs: waiting for a macOS runner on #$number"
end=$((SECONDS + 5400))
while :; do
  sleep 15
  IFS=$'\t' read -r id status conclusion < <(job 2> /dev/null; echo) || true
  if [ -n "$id" ] && [ "$id" != "$before" ] && [ "$status" = completed ]; then break; fi
  [ $SECONDS -lt $end ] || stop "no result after 90 minutes"
done
gh api -X DELETE "$api/issues/$number/labels/references" --silent 2> /dev/null || true
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
gh api "$api/actions/jobs/$id/logs" | tr -d '\r' | sed -E 's/^[^ ]+Z //' > "$tmp/log"
if [ "$conclusion" != success ]; then
  grep -E '^BROKEN|^error|##\[error\]' "$tmp/log" >&2 || true
  stop "the job ended with $conclusion: https://github.com/$repo/actions, job $id"
fi
sed -n '/^refs-begin$/,/^refs-end$/{//!p;}' "$tmp/log" | tr -d '\n' | base64 -d > "$tmp/refs.tgz"
[ -s "$tmp/refs.tgz" ] || stop "the job printed no references"
sum=$( (sha256sum 2> /dev/null || shasum -a 256) < "$tmp/refs.tgz" | cut -d' ' -f1)
grep -qxF "sha256 $sum" "$tmp/log" || stop "the references in the log are incomplete"
mkdir "$tmp/new"
tar -xzf "$tmp/refs.tgz" -C "$tmp/new"
[ -z "$(find "$tmp/new" ! -type f ! -type d)" ] || stop "the archive holds more than files"
[ "$(git rev-parse HEAD)" = "$head" ] || stop "the branch moved while this ran, so nothing was changed"
cp -R "$tmp/new/." "$refs/"
# References of deleted fixtures.
node -e '
const fs = require("fs"), dir = process.argv[1], { cases } = JSON.parse(fs.readFileSync(`${dir}/manifest.json`));
for (const group of fs.readdirSync(dir, { withFileTypes: true })) if (group.isDirectory()) {
  for (const name of fs.readdirSync(`${dir}/${group.name}`)) {
    if (!cases[`${group.name}/${name}`]) fs.rmSync(`${dir}/${group.name}/${name}`, { recursive: true });
  }
}' "$refs"
node harness/runner/bin/harness.mjs stale --platform macos-15-arm64 || stop "some references are still out of date"
echo "macos-refs: done. Commit $refs"
