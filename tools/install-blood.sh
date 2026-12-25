#!/bin/sh
# Installs the pinned Blood toolchain into ~/.local/blood after checking its SHA-256.
set -eu
ver=0.0.23
case "$(uname -sm)" in
  "Darwin arm64") host=macos-arm64; sum=f211878a859e2c230a952092a10b07979783afc18d68ab321f4ea927c3e34355 ;;
  "Linux x86_64") host=linux-x86_64; sum=22bc7b4896607dfc0d69dab91db54416b94367b81646e77d12054f682866ec9a ;;
  "Linux aarch64") host=linux-arm64; sum=d91624e00ac7560d213b17b6e0e44bd147710971a15a4fbd6985bf6efb506d7e ;;
  *) echo "no pinned Blood build for $(uname -sm)" >&2; exit 1 ;;
esac
dir="${BLOOD_HOME:-$HOME/.local/blood}"
if [ -x "$dir/blood" ] && "$dir/blood" --version | grep -q "^blood $ver "; then
  echo "blood $ver is already in $dir"; exit 0
fi
if [ -e "$dir" ]; then echo "$dir exists and is not Blood $ver; move it away first" >&2; exit 1; fi
tmp=$(mktemp -d)
trap 'chmod -R u+w "$tmp"; rm -rf "$tmp"' EXIT
curl -fsSL "https://github.com/anomalyco/blood/releases/download/v$ver/blood-$ver-$host.tar.gz" -o "$tmp/blood.tar.gz"
if command -v sha256sum >/dev/null; then got=$(sha256sum "$tmp/blood.tar.gz"); else got=$(shasum -a 256 "$tmp/blood.tar.gz"); fi
[ "${got%% *}" = "$sum" ] || { echo "checksum mismatch for $host" >&2; exit 1; }
mkdir "$tmp/out"
tar -xzf "$tmp/blood.tar.gz" -C "$tmp/out"
mkdir -p "$(dirname "$dir")"
mv "$tmp/out" "$dir"
echo "installed blood $ver in $dir"
