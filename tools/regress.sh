#!/usr/bin/env bash
#
# GoMvme147 regression run (D1, s84).
#
# Builds the emulator with TRACE_MODE (one build per compiler), then replays every
# reference of tools/regress.list headless and unpaced, and compares the TRACE_HASH
# lines with the reference. Exit code 0 when every run passes.
#
#   tools/regress.sh [options] [name...]        names: subset of the list (default: all)
#     -c "gcc-15 clang"   compilers (default: $CC, else cc)
#     -l file             reference list (default: tools/regress.list)
#     -B                  no build (use the binaries already built)
#     -R                  record: write <ref>.new for each selected reference (until / stop
#                         of the list), no comparison; check it, then rename it to <ref>
#     -p                  paced at real time (no MVME_TRACE_FAST), as an interactive run
#     -w                  windows shown (default: SDL dummy video driver, nothing on screen)
#
#   Environment: CFLAGS (default -O3 -fwrapv -fno-strict-aliasing), SDL3_CFLAGS / SDL3_LIBS,
#   SLIRP_CFLAGS / SLIRP_LIBS (default: pkg-config, else /usr/local), BUILD (default build/regress).
#
# Written for bash 3.2 (macOS) and Linux: no associative arrays, no `timeout`.
#
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SRC="$ROOT/GoMvme147"
LIST="$ROOT/tools/regress.list"
BUILD="${BUILD:-$ROOT/build/regress}"
COMPILERS="${CC:-cc}"
DO_BUILD=1
RECORD=0
FAST=1
HEADLESS=1

while getopts "c:l:BRpwh" opt; do
    case $opt in
        c) COMPILERS="$OPTARG" ;;
        l) LIST="$OPTARG" ;;
        B) DO_BUILD=0 ;;
        R) RECORD=1 ;;
        p) FAST=0 ;;
        w) HEADLESS=0 ;;
        *) sed -n '4,22p' "$0"; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
SELECT="$*"

expand() { case "$1" in "~"|"~/"*) printf '%s\n' "$HOME${1#\~}" ;; *) printf '%s\n' "$1" ;; esac; }

flags_of() {    # $1 pkg-config name, $2 cflags|libs, $3 fallback
    if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists "$1" 2>/dev/null; then
        pkg-config --"$2" "$1"
    else
        printf '%s\n' "$3"
    fi
}
SDL3_CFLAGS="${SDL3_CFLAGS:-$(flags_of sdl3 cflags "-I/usr/local/include -I/usr/local/include/SDL3")}"
SDL3_LIBS="${SDL3_LIBS:-$(flags_of sdl3 libs "-L/usr/local/lib -Wl,-rpath,/usr/local/lib -lSDL3")}"
SLIRP_CFLAGS="${SLIRP_CFLAGS:-$(flags_of slirp cflags "-I/usr/local/include")}"
SLIRP_LIBS="${SLIRP_LIBS:-$(flags_of slirp libs "-L/usr/local/lib -lslirp")}"
CFLAGS="${CFLAGS:--O3 -fwrapv -fno-strict-aliasing}"

# ---------------------------------------------------------------------------- build
build() {       # $1 compiler -> $BUILD/<compiler>/GoMvme147-trace
    local cc="$1" dir="$BUILD/$(basename "$1")" ok=1 pids="" f o
    mkdir -p "$dir"
    echo "== build with $cc ($("$cc" --version 2>/dev/null | head -1))"
    # SDL_ prefix also finds <SDL.h> through the SDL3 directory (system.h includes "SDL.h")
    local inc="-I$SRC -I$SRC/Roms $SDL3_CFLAGS $(echo "$SDL3_CFLAGS" | sed 's#-I\([^ ]*\)#-I\1/SDL3#g') $SLIRP_CFLAGS"
    for f in "$SRC"/*.c; do
        o="$dir/$(basename "${f%.c}").o"
        if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ -n "$(find "$SRC" -name '*.h' -newer "$o" -print -quit)" ]; then
            "$cc" -c $CFLAGS -DTRACE_MODE $inc "$f" -o "$o" 2>>"$dir/build.log" || ok=0
        fi
    done
    [ $ok = 1 ] && "$cc" -o "$dir/GoMvme147-trace" "$dir"/*.o $SDL3_LIBS $SLIRP_LIBS -lz -lm 2>>"$dir/build.log" || ok=0
    if [ $ok = 0 ]; then
        echo "   BUILD FAILED, see $dir/build.log"; grep -E "error" "$dir/build.log" | head -5
        return 1
    fi
}

# ---------------------------------------------------------------------------- one run
# $1 binary, $2 log, then the fields of the list line
run_one() {
    local bin="$1" log="$2" name="$3" config ref until="$6" stop="$7" shift_="$8" tmo="$9" send="${10:--}"
    config=$(expand "$4"); ref=$(expand "$5")
    local out="${log%.log}.trace" refenv="$ref" untilenv=""
    if [ $RECORD = 1 ]; then
        out="$ref.new"; refenv="/nonexistent"
        [ "$until" != "-" ] && untilenv="$until"
    elif [ ! -f "$ref" ]; then
        echo "MISSING ref"; return 3
    fi
    [ -f "$config" ] || { echo "MISSING config"; return 3; }
    (
        [ $HEADLESS = 1 ] && export SDL_VIDEODRIVER=dummy
        [ $FAST = 1 ] && export MVME_TRACE_FAST=1
        export MVME_CONFIG="$config" MVME_TRACE_REF="$refenv" MVME_TRACE_FILE="$out" \
               MVME_TRACE_SHIFT="$shift_" MVME_TRACE_STOP="$stop" MVME_TRACE_EXIT=1
        [ -n "$untilenv" ] && export MVME_TRACE_UNTIL="$untilenv"
        [ "$send" != "-" ] && export MVME_TRACE_SEND="$send"
        exec "$bin"
    ) >"$log" 2>&1 &
    local pid=$! t=0
    while kill -0 $pid 2>/dev/null; do
        if [ $t -ge "$tmo" ]; then
            kill $pid 2>/dev/null; sleep 1; kill -9 $pid 2>/dev/null
            wait $pid 2>/dev/null
            echo "TIMEOUT after ${tmo} s"; return 2
        fi
        sleep 1; t=$((t + 1))
    done
    wait $pid; local rc=$?
    local summary
    summary=$(grep -E "TRACE_HASH: (PASS|FAIL|STOP reached|UNTIL reached)" "$log" | tail -1 | sed 's/^TRACE_HASH: //')
    case $rc in
        0) echo "${summary:-exit 0, no summary}" ;;
        1) echo "$summary"; grep -A2 "TRACE_HASH: divergence" "$log" | sed 's/^/      /' ;;
        *) echo "ERROR exit $rc (see $log)"; tail -3 "$log" | sed 's/^/      /' ;;
    esac
    return $rc
}

# ---------------------------------------------------------------------------- main
[ -f "$LIST" ] || { echo "no list $LIST"; exit 2; }
fails=0; runs=0
for cc in $COMPILERS; do
    if [ $DO_BUILD = 1 ]; then build "$cc" || { fails=$((fails + 1)); continue; }; fi
    bin="$BUILD/$(basename "$cc")/GoMvme147-trace"
    [ -x "$bin" ] || { echo "no binary $bin"; fails=$((fails + 1)); continue; }
    mkdir -p "$BUILD/logs"
    while read -r name config ref until stop shift_ tmo send rest; do
        case "$name" in ""|"#"*) continue ;; esac
        if [ -n "$SELECT" ]; then
            case " $SELECT " in *" $name "*) ;; *) continue ;; esac
        fi
        log="$BUILD/logs/$(basename "$cc")-$name.log"
        printf '   %-16s %-8s ' "$name" "$(basename "$cc")"
        start=$(date +%s)
        res=$(run_one "$bin" "$log" "$name" "$config" "$ref" "$until" "$stop" "$shift_" "$tmo" "${send:--}")
        rc=$?
        echo "[$(( $(date +%s) - start )) s] $res"
        runs=$((runs + 1))
        [ $rc = 0 ] || fails=$((fails + 1))
        [ $RECORD = 1 ] && [ $rc = 0 ] && echo "      recorded $(expand "$ref").new ($(wc -l < "$(expand "$ref").new" | tr -d ' ') lines)"
    done < "$LIST"
done
echo "== $runs run(s), $fails failure(s)"
[ $fails = 0 ]
