#!/bin/bash
# train.sh SHA NAME: the whole check of a joined commit, in the order the merge needs.
M=$HOME/MyProjects/nosferatab/.mac; S=$1; N=$2
export NOSFERATAB_HOME=$M/tmp/nthome PATH="$M/bin:$M/shim4:$HOME/.rustup/toolchains/1.97.1-aarch64-apple-darwin/bin:$HOME/.blood/bin:$PATH" CARGO_HOME=$M/cargo-home NT_DEPS_CACHE=$M/deps BLOOD_CACHE_DIR=$M/blood-cache BLOOD_PKG_CACHE=$M/blood-pkg BLOOD_JOBS=9 HARNESS_CACHE=$M/chromium
cd $M/main || exit 1; [ -z "$(git status --porcelain | grep -v '^??')" ] || { echo "clone not clean"; exit 1; }
git -c advice.detachedHead=false checkout -q --detach $S && git log -1 --format='%H %s'
T=$(date +%s); el() { echo "[$(( $(date +%s)-T )) s] $*"; }
bash native/deps/build.sh v8 skia text > $M/logs/$N-deps.log 2>&1; el "deps $?: $(tail -3 $M/logs/$N-deps.log | tr '\n' ' ')"; bash native/deps/build.sh > $M/logs/$N-deps2.log 2>&1; R=$?; el "rest of deps $R"; [ $R = 0 ] || { grep -B1 -A6 "error" $M/logs/$N-deps2.log | head -40; echo "STOPPED: the native libraries do not build"; exit 1; }; blood pkg fetch 2>&1 | tail -1
blood check > $M/logs/$N-check.log 2>&1; el "check $?"; tail -3 $M/logs/$N-check.log
( sleep 60; for i in 1 2 3; do date +%T; python3 $M/bin/load.py; uptime; sleep 70; done ) > $M/logs/$N-load.txt 2>&1 & W=$!
blood test > $M/logs/$N-test.log 2>&1; el "test $?"; grep -E 'picked=' $M/logs/$N-test.log | tail -1; grep -q 'failed=0 .*refused=0' $M/logs/$N-test.log || grep -vE '^  pass|\) (native|vm)$' $M/logs/$N-test.log | head -c 7000
for t in "nt.v8.an emptied table gives its memory back on a Mac"; do BLOOD_NO_VERDICT_CACHE=1 blood test "$t" --engine native > $M/logs/$N-alone.log 2>&1; el "alone exit $?: $t"; grep -E 'pass|fail|memory_tests|picked=' $M/logs/$N-alone.log | sort -u | cut -c1-250; done
export TMPDIR=$M/tmp; B=out/$N/nosferatab
bash tools/build.sh $B 2>&1 | tail -2; el build; ls -l $B
node tools/crash-test.mjs $B; el "crash exit $?"; node tools/lanes-test.mjs $B; el "lanes exit $?"; node tools/workers-test.mjs $B; el "workers exit $?"
[ -n "$SHORT" ] && { wait $W; ls -d "$HOME/Library/Application Support/nosferatab" "$(getconf DARWIN_USER_CACHE_DIR)nosferatab-rules" 2>&1; exit; }
C=$B; if [ -f tools/sign-mac.sh ]; then C=$B-signed; cp $B $C; sh tools/sign-mac.sh $C; el "signed ad hoc, exit $?"; codesign -dv $C 2>&1 | grep -E 'flags|Signature|TeamId'; fi
python3 tools/check-sandbox.py $C --online; el "sandbox exit $?"
[ -f harness/idp/check.py ] && { python3 harness/idp/check.py $B; el "idp exit $?"; }
node harness/perf/video.mjs --only start,memory --browser $B > $M/logs/$N-video.txt 2>&1; el "video exit $?"; tail -20 $M/logs/$N-video.txt
wait $W; ls -d "$HOME/Library/Application Support/nosferatab" 2>&1; pgrep -fl "$N/nosferatab"; uptime
