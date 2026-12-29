#!/usr/bin/env bash
# Builds the website into out/site:   site/build.sh
#
# Needs Clang with wasm-ld and the Blood that tools/install-blood.sh installs.
set -euo pipefail
cd "$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"
export PATH="${NT_BLOOD:-$HOME/.local/blood}:$PATH"

out=$PWD/out/site
rm -rf "$out"
mkdir -p "$out/fonts"
(cd site && blood pkg fetch && blood check && blood build nosferatab_site.web --cdylib --target wasm32-unknown-unknown --opt z -o "$out/site.wasm")
(cd site/game && blood pkg fetch && blood check && blood build nosferatab_game.web --cdylib --target wasm32-unknown-unknown --opt 3 -o "$out/game.wasm")
cp -R site/web/. "$out"
cp docs/assets/{logo,nosferatab}.svg "$out"
cp docs/assets/fonts/{anton.woff2,anton-OFL.txt} examples/app/src/fonts/* "$out/fonts"
# Browsers keep each file for ten minutes. With the build in every address, nobody gets an old script beside a new page.
v=$(cd "$out" && cat *.html *.js host/*.js *.css *.wasm | cksum | cut -d' ' -f1)
perl -pi -e "s/(['\"](?:\.\.?\/)*(?:host\/)?[a-z]+\.(?:js|css|wasm))(['\"])/\$1?v=$v\$2/g" "$out"/*.html "$out"/*.js "$out"/host/*.js
