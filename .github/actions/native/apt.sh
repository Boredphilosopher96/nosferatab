#!/usr/bin/env bash
# Installs the system packages that linking and drawing need on Linux. "start" does it in the background while other
# steps run, and "wait" waits until it is done.
set -euo pipefail
log=$RUNNER_TEMP/apt.log result=$RUNNER_TEMP/apt.result
packages=(libfontconfig-dev libcurl4-openssl-dev fonts-dejavu-core)
# What Playwright installs for Chromium on Ubuntu. The lists of passing fixtures and web platform tests were made with
# these. They must be there before Chromium draws the references, or pages that need them compare with other fonts.
packages+=(fonts-freefont-ttf fonts-ipafont-gothic fonts-liberation fonts-noto-color-emoji fonts-tlwg-loma-otf fonts-unifont fonts-wqy-zenhei)
case "$1" in
  start)
    [ ! -e "$log" ] || exit 0
    : > "$log"
    nohup "$0" install > "$log" 2>&1 < /dev/null &
    ;;
  install)
    trap 'echo $? > "$result"' EXIT
    # Without this file, installing doesn't rebuild the index of all manual pages.
    sudo rm -f /var/lib/man-db/auto-update
    # Updating the package lists is slow, so do it only when the image's own lists don't work.
    sudo apt-get install -yq "${packages[@]}" || { sudo apt-get update -q && sudo apt-get install -yq "${packages[@]}"; }
    echo "installing took $SECONDS s"
    ;;
  wait)
    "$0" start
    until [ -s "$result" ]; do sleep 0.2; done
    cat "$log"
    exit "$(cat "$result")"
    ;;
esac
