#!/usr/bin/env bash
# Compares the browser of this branch with its macOS references on GitHub's macOS runner, and puts the
# report and our side of every picture that differs into the directory given, or harness/out/macos. Run it
# on the branch of an open pull request, with everything committed and pushed. It waits for a scarce
# runner, so run it in the background.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
stop() { echo "macos-compare: $*" >&2; exit 1; }

to=${1:-harness/out/macos}
branch=$(git symbolic-ref --short HEAD) || stop "check out the pull request's branch first"
head=$(git rev-parse HEAD)
repo=$(git remote get-url origin | sed -E 's#(\.git)?/?$##; s#.*[:/]([^/]+/[^/]+)$#\1#')
api="repos/$repo"
read -r number remote < <(gh api "$api/pulls?state=open&head=${repo%%/*}:$branch" -q '.[0] | "\(.number // "") \(.head.sha // "")"')
[ -n "$number" ] || stop "no open pull request for $branch"
[ "$remote" = "$head" ] || stop "push your commits first: the pull request is at ${remote:0:8}"

# The newest job for this commit. A run for another label leaves a skipped one.
job() {
  gh api "$api/commits/$head/check-runs?check_name=compare&filter=all&per_page=100" \
    -q '[.check_runs[] | select(.conclusion != "skipped")] | max_by(.id) // empty | [.id, .status, .conclusion // "-"] | @tsv'
}
before=$(job | cut -f1)
gh api -X DELETE "$api/issues/$number/labels/compare" --silent 2> /dev/null || true
gh api "$api/issues/$number/labels" -f 'labels[]=compare' --silent
echo "macos-compare: waiting for a macOS runner on #$number"
end=$((SECONDS + 5400))
while :; do
  sleep 15
  IFS=$'\t' read -r id status conclusion < <(job 2> /dev/null; echo) || true
  if [ -n "$id" ] && [ "$id" != "$before" ] && [ "$status" = completed ]; then break; fi
  [ $SECONDS -lt $end ] || stop "no result after 90 minutes"
done
gh api -X DELETE "$api/issues/$number/labels/compare" --silent 2> /dev/null || true
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
gh api "$api/actions/jobs/$id/logs" | tr -d '\r' | sed -E 's/^[^ ]+Z //' > "$tmp/log"
if [ "$conclusion" != success ]; then
  grep -E '^BROKEN|^error|##\[error\]' "$tmp/log" >&2 || true
  stop "the job ended with $conclusion: https://github.com/$repo/actions, job $id"
fi
sed -n '/^out-begin$/,/^out-end$/{//!p;}' "$tmp/log" | tr -d '\n' | base64 -d > "$tmp/out.tgz"
[ -s "$tmp/out.tgz" ] || stop "the job printed no result"
sum=$( (sha256sum 2> /dev/null || shasum -a 256) < "$tmp/out.tgz" | cut -d' ' -f1)
grep -qxF "sha256 $sum" "$tmp/log" || stop "the result in the log is incomplete"
mkdir "$tmp/new"
tar -xzf "$tmp/out.tgz" -C "$tmp/new"
[ -z "$(find "$tmp/new" ! -type f ! -type d)" ] || stop "the archive holds more than files"
mkdir -p "$to"
cp -R "$tmp/new/." "$to/"
grep -E '^fail|cases match' "$tmp/log" || true
echo "macos-compare: done. The report and the pictures are in $to"
