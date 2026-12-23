#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags=(-Wall -Wextra -Werror -Os -fsanitize=address,undefined
       -fno-omit-frame-pointer -fno-sanitize-recover=all)
host=(-DHOST_TEST -Isrc -Isrc/core -Isrc/fg -Isrc/vt
      src/core/build_profile.c src/vt/vt_config.c src/vt/vt_timecycle.c
      src/vt/vt_camera.c src/vt/vt_antidowngrade.c)

run_test() {
    local name=$1
    shift
    echo "Running $name"
    "${CC:-clang}" "${flags[@]}" "src/tests/$name.c" "$@" -o "$out/$name"
    "$out/$name"
}

run_test test_resolution "${host[@]}" src/core/ps5_sys.c -lm
run_test test_lfc_sched -Isrc/lfc
run_test test_fg_sched -Isrc/fg
run_test test_hardening "${host[@]}" -Isrc/lfc src/core/heap_patch.c src/vt/vt_bridge.c -lm
printf 'static const uint8_t VT_UI_HTML[]={0};\n' > "$out/vt_ui_blob.h"
printf 'static const uint8_t VT_ICON_PNG[]={0};\n' > "$out/vt_icon_data.h"
run_test test_lsfg_web -I"$out" "${host[@]}" src/core/ps5_sys.c -lm
lsfg=(-Isrc -Isrc/fg/lsfg src/fg/lsfg/graph.c src/fg/lsfg/gpu/ng_{graph,gpu_words}.c)
run_test test_lsfg_graph "${lsfg[@]}"
run_test test_lsfg_agc "${lsfg[@]}" src/fg/lsfg/agc.c src/fg/lsfg/submit.c
if [[ -n "${VT_LSFG_PACK_ROOT:-}" ]]; then
    make -C src/fg/lsfg check CC="${CC:-clang}" CFLAGS="${flags[*]}" PACK_ROOT="$VT_LSFG_PACK_ROOT"
fi
