# Writes a copy of frank-cpc's z80.cpp into the build directory whose RAM has
# 128 KB. The submodule itself stays untouched.
#
# Input:  Z80_SOURCE (the original file), Z80_PATCHED (output path)
#
# The core reads the lower 64 KB of the CPC's RAM from ram_shadow, an array
# of 64 KB, and takes a 6128's second 64 KB from behind the first in pbRAM.
# cpcmachine.cpp has pbRAM point at ram_shadow; with 128 KB there, both are
# one block and nothing is kept twice.

file(READ "${Z80_SOURCE}" source)
set(from "byte ram_shadow[65536] ")
string(FIND "${source}" "${from}" first)
string(FIND "${source}" "${from}" last REVERSE)
if(first EQUAL -1 OR NOT first EQUAL last)
    message(FATAL_ERROR "patch_z80: expected once in z80.cpp: ${from}")
endif()
string(REPLACE "${from}" "byte ram_shadow[131072] " source "${source}")
file(WRITE "${Z80_PATCHED}" "${source}")
