#!/bin/bash
# Builds two programs that run the CPC core (frank-cpc's Caprice32, never
# edited) with rp/src/cpc/cpcmachine.cpp on the PC:
#   cpctest      with the firmware's line-based CRTC (rp/src/cpc/cpccrtc.cpp)
#   cpctest_ref  with Caprice32's own CRTC (crtc.cpp), the reference
set -Eeo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
CORE=$ROOT/third_party/frank-cpc/src
OUT=$HERE/build
mkdir -p "$OUT"
FLAGS=(-std=c++17 -O2 -DLSB_FIRST=1 -I"$ROOT/rp/src/cpc/shim" -I"$ROOT/rp/src/cpc"
       -I"$CORE/cap32" -I"$CORE")
for f in cap32 crtc psg disk asic tape; do
  g++ "${FLAGS[@]}" -w -c "$CORE/cap32/$f.cpp" -o "$OUT/$f.o"
done
# z80.cpp with 128 KB of RAM, as in the firmware.
cmake -DZ80_SOURCE="$CORE/cap32/z80.cpp" -DZ80_PATCHED="$OUT/z80.cpp" \
      -P "$ROOT/rp/src/cpc/patch_z80.cmake"
g++ "${FLAGS[@]}" -w -c "$OUT/z80.cpp" -o "$OUT/z80.o"
# fdc.cpp with its tracks from cpcdisk, as in the firmware.
cmake -DFDC_SOURCE="$CORE/cap32/fdc.cpp" -DFDC_PATCHED="$OUT/fdc.cpp" \
      -P "$ROOT/rp/src/cpc/patch_fdc.cmake"
g++ "${FLAGS[@]}" -w -c "$OUT/fdc.cpp" -o "$OUT/fdc.o"
for f in cpcmachine cpccrtc; do
  g++ "${FLAGS[@]}" -Wall -c "$ROOT/rp/src/cpc/$f.cpp" -o "$OUT/$f.o"
done
g++ "${FLAGS[@]}" -Wall -Wextra -DCPC_HOST_TEST -c "$ROOT/rp/src/cpc/cpcdisk.cpp" \
    -o "$OUT/cpcdisk.o"
g++ "${FLAGS[@]}" -Wall -c "$HERE/refglue.cpp" -o "$OUT/refglue.o"
gcc -std=c11 -O2 -Wall -Wextra -DCPC_HOST_TEST -I"$ROOT/rp/src/cpc" \
    -c "$ROOT/rp/src/cpc/cpcscreen.c" -o "$OUT/cpcscreen.o"
gcc -std=c11 -O2 -Wall -Wextra -I"$ROOT/rp/src/cpc" \
    -c "$ROOT/rp/src/cpc/cpckeymap.c" -o "$OUT/cpckeymap.o"
gcc -std=c11 -O2 -Wall -Wextra -I"$ROOT/rp/src/cpc" \
    -c "$ROOT/rp/src/cpc/cpcautotype.c" -o "$OUT/cpcautotype.o"
gcc -std=c11 -O2 -Wall -Wextra -I"$ROOT/rp/src/cpc" \
    -c "$ROOT/rp/src/cpc/cpcplug.c" -o "$OUT/cpcplug.o"
gcc -std=c11 -O2 -Wall -Wextra -DCPC_HOST_TEST -I"$ROOT/rp/src/cpc" \
    -c "$ROOT/rp/src/cpc/cpcsound.c" -o "$OUT/cpcsound.o"
COMMON=("$OUT"/{z80,cap32,psg,fdc,disk,asic,tape,cpcmachine,cpckeymap,cpcdisk,cpcautotype,cpcplug}.o)
WRAP=-Wl,--wrap=_Z10crtc_cyclei
g++ "${FLAGS[@]}" -Wall -DCPC_HOST_TEST "$HERE/cpctest.cpp" "${COMMON[@]}" \
    "$OUT/cpccrtc.o" "$OUT/cpcscreen.o" "$OUT/cpcsound.o" \
    $WRAP -o "$OUT/cpctest"
g++ "${FLAGS[@]}" -Wall -DCPCTEST_REF "$HERE/cpctest.cpp" "${COMMON[@]}" \
    "$OUT/crtc.o" "$OUT/refglue.o" $WRAP -o "$OUT/cpctest_ref"
echo "built $OUT/cpctest and $OUT/cpctest_ref"
