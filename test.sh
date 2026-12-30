#!/bin/bash
# Host tests: every test of src/tests, built and run on this computer (no console needed).
#   ./test.sh          all of them
#   ./test.sh quick    without the large one (hardening, about a minute)
# Each test has a time limit; a test that hangs is closed and reported. Results and logs go to build/tests/.
cd "$(dirname "$0")" || exit 1
O="$PWD/build/tests"; rm -rf "$O"; mkdir -p "$O"
CC=${CC:-/usr/bin/clang}
A="-fsanitize=address,undefined -fno-omit-frame-pointer"
I="-DHOST_TEST -Isrc -Isrc/core -Isrc/fg -Isrc/lfc -Isrc/vt"
V="src/vt/vt_config.c src/vt/vt_timecycle.c src/vt/vt_camera.c src/vt/vt_antidowngrade.c"
F="-Wall -Wextra -Werror -Wno-unused-function -O1 $A"
X86=""; [ "$(uname -s)" = Darwin ] && X86="-arch x86_64"     # these tests run x86-64 code of the payload itself
: > "$O/summary.txt"

limit() {   # limit SECONDS cmd...: runs in its own process group and closes the whole group when time is up
    python3 - "$@" <<'PY'
import os, signal, subprocess, sys
p = subprocess.Popen(sys.argv[2:], start_new_session=True)
try: sys.exit(p.wait(float(sys.argv[1])))
except subprocess.TimeoutExpired:
    os.killpg(p.pid, signal.SIGKILL); print("TIME LIMIT: closed after", sys.argv[1], "s"); sys.exit(124)
PY
}
run() {     # run SECONDS NAME compiler-and-arguments...
    local lim=$1 n=$2 rc; shift 2
    if "$@" -o "$O/$n" > "$O/$n.build.log" 2>&1; then
        mkdir -p "$O/work/$n"
        (cd "$O/work/$n" && TMPDIR="$O/work/$n" limit "$lim" "$O/$n" $RUNARG > "$O/$n${RUNARG:+-$RUNARG}.log" 2>&1); rc=$?
        if [ $rc = 0 ]; then echo "ok    $n${RUNARG:+ ($RUNARG)}"; else echo "FAIL  $n${RUNARG:+ ($RUNARG)}  rc=$rc  $(tail -1 "$O/$n${RUNARG:+-$RUNARG}.log" | cut -c1-110)"; fi
    else
        echo "FAIL  $n  does not compile: $(grep -m1 error "$O/$n.build.log" | cut -c1-160)"
    fi >> "$O/summary.txt"
}

[ "$1" = quick ] || run 240 hardening $CC -Wall -Wextra -Werror -Os $A -Wno-unused-function $I src/tests/test_hardening.c src/core/build_profile.c src/core/heap_patch.c src/vt/vt_bridge.c $V &
run 120 resolution $CC -Wall -Wextra -Werror -Os $A $I src/tests/test_resolution.c src/core/build_profile.c src/core/ps5_sys.c $V &
run 120 xom_fg     $CC -Os -w $I src/tests/test_xom_fg.c src/core/build_profile.c src/core/xom_inject.c src/fg/fg_host.c src/vt/vt_bridge.c $V &
run 120 lfc_sched  $CC -Wall -Wextra -Werror -Os $A -Isrc/lfc src/tests/test_lfc_sched.c &
run 120 fg_sched   $CC -Wall -Wextra -Werror -Os $A -Isrc/fg src/tests/test_fg_sched.c &
wait
run 120 web     $CC -w -DHOST_TEST -Isrc -Isrc/core -Isrc/fg -Isrc/vt src/tests/test_web.c src/vt/vt_web.c src/vt/vt_config.c src/vt/vt_timecycle.c src/vt/vt_camera.c src/core/build_profile.c -lpthread &
run 120 end     $CC -w -DHOST_TEST -Isrc -Isrc/core src/tests/test_end.c src/core/ps5_sys.c &
run 120 fg_grab $CC -Wall -Wextra -Werror -Os $A -Isrc -Isrc/fg src/tests/test_fg_grab.c &
run 120 render  $CC -w -Isrc/vt -Isrc/fg -Isrc/core src/tests/test_render.c &
run 120 look    $CC $X86 -w -O1 -DHOST_TEST -Isrc -Isrc/core -Isrc/fg -Isrc/vt src/tests/test_look.c src/core/build_profile.c src/vt/vt_timecycle.c -lm &
run 120 ids     $CC -w -DHOST_TEST -Isrc/core -Isrc/fg -Isrc/vt -Isrc src/tests/test_ids.c &
wait
run 120 gain        $CC -w -O1 -DHOST_TEST -Isrc -Isrc/core -Isrc/fg -Isrc/vt src/tests/test_gain.c -lm &
run 120 view        $CC $X86 -Wall -Wextra -Wno-unused-function -O1 -Isrc/vt -Isrc/core src/tests/test_view.c -lm &
run 120 remake      $CC -Wall -Wextra -Wno-unused-function -Isrc/vt $A src/tests/test_remake.c &
run 120 view_bridge $CC -w $I src/tests/test_view_bridge.c src/core/build_profile.c src/core/xom_inject.c src/fg/fg_host.c $V &
run 120 tile        $CC -w -DHOST_TEST -Isrc -Isrc/vt -Isrc/core src/tests/test_tile.c src/vt/vt_mediatile.c &
wait
run 120 vigloop $CC $F $I src/tests/test_vigloop.c src/core/build_profile.c $V src/vt/vt_web.c &
run 120 vigkeys $CC $F -Isrc/vt src/tests/test_vigkeys.c &
run 120 vigmod  $CC $F -Isrc/vt src/tests/test_vigmod.c &
run 120 fg_tint      $CC $X86 -Wall -Wextra -Werror -Wno-unused-function -O1 -Isrc/core -Isrc/fg -Isrc/vt -Isrc src/tests/test_fg_tint.c &
run 120 fg_tint_same $CC $X86 -Wall -Wextra -Werror -O1 -Isrc/core -Isrc/fg -Isrc/vt -Isrc src/tests/test_fg_tint_same.c &
wait
RUNARG=night run 120 vigkeys $CC $F -Isrc/vt src/tests/test_vigkeys.c
PYTEST=src/tests/test_read_record.py
mkdir -p "$O/work/read_record"
if limit 120 python3 -B $PYTEST "$O/work/read_record" > "$O/read_record.log" 2>&1; then echo "ok    read_record (python)"; else echo "FAIL  read_record (python)  rc=$?  $(tail -1 "$O/read_record.log" | cut -c1-110)"; fi >> "$O/summary.txt"

sort "$O/summary.txt"
n=$(grep -c '^ok' "$O/summary.txt"); f=$(grep -c '^FAIL' "$O/summary.txt")
echo "$n passed, $f failed (logs in build/tests/)"
[ "$f" = 0 ]
