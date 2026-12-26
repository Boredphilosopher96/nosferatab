#!/bin/sh
# Signs a built nosferatab for macOS with the hardened runtime. Without it anybody can start the program
# with a library of their own inside, which then reads the Keychain as nosferatab. The program refuses to
# use the Keychain until this is done.
#
#   tools/sign-mac.sh out/nosferatab [IDENTITY]
#
# IDENTITY is a certificate from `security find-identity -v -p codesigning`. Without one the signature
# has no name, and the Keychain asks again after every build.
set -eu
codesign --force --sign "${2:--}" --identifier io.github.boredphilosopher96.nosferatab --options runtime \
  --entitlements "$(dirname "$0")/mac-entitlements.plist" "$1"
codesign --verify --strict "$1"
