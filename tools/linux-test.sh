#!/usr/bin/env bash
# Starts a release for Linux on clean systems, in Docker, with nothing installed there.
#
#   tools/linux-test.sh ARCHIVE [IMAGE...]     (default: the oldest and newest that it must run on)
#
# The images have neither fonts nor certificates, so they get this machine's. PAGE is an address that it opens over HTTPS.
set -euo pipefail
archive=$(cd "$(dirname "${1:?name the archive}")" && pwd)/$(basename "$1")
shift
[ $# -gt 0 ] || set -- debian:11 ubuntu:22.04 debian:12 amazonlinux:2023 rockylinux:9 fedora:43
page=${PAGE:-https://example.com/}
certs=${SSL_CERT_FILE:-/etc/ssl/certs/ca-certificates.crt}
fonts=$(dirname "$(fc-match -f '%{file}' DejaVuSans)")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
tar -xzf "$archive" -C "$work" --strip-components=1

try() { # image
  docker run --rm --network host -e HTTPS_PROXY="${HTTPS_PROXY:-}" -e SSL_CERT_FILE=/certs.pem -v "$certs:/certs.pem:ro" -v "$fonts:/usr/share/fonts/test:ro" \
    -v "$work/nosferatab:/usr/local/bin/nosferatab:ro" "$1" sh -ec '
      cd /tmp
      echo "<title>Test</title><h1>Hello</h1>" > page.html
      nosferatab doctor "$0"
      nosferatab capture page.html --out shots
      test -s shots/screenshot.png' "$page"
}
jobs=()
for image; do
  try "$image" > "$work/log$(printf %s "$image" | tr '/:' '__')" 2>&1 &
  jobs+=($!)
done
failed=0
for image; do
  ok=works
  wait "${jobs[0]}" || ok=FAILS failed=1
  jobs=("${jobs[@]:1}")
  echo "== $image: $ok"
  cat "$work/log$(printf %s "$image" | tr '/:' '__')"
done
exit $failed
