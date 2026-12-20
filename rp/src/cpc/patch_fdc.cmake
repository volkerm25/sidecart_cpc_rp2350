# Writes a copy of frank-cpc's fdc.cpp into the build directory with the
# disc drives' tracks taken from cpcdisk (rp/src/cpc/cpcdisk.cpp). The
# submodule itself stays untouched.
#
# Input:  FDC_SOURCE (the original file), FDC_PATCHED (output path)
#
# Caprice32's t_drive holds every track of a disc (about 168 KB), too much
# for the RP2040. fdc.cpp reaches a track in exactly one way, at the start of
# each command:
#     active_track = &active_drive->track[active_drive->current_track][side];
# The copy asks cpcdisk instead, which keeps the one track in RAM and
# allocates only the drive's fields before the track array. Every
# replacement must find its text, or the build stops.

file(READ "${FDC_SOURCE}" source)

function(fdc_replace from to count)
    string(LENGTH "${source}" before)
    string(REPLACE "${from}" "${to}" patched "${source}")
    string(LENGTH "${patched}" after)
    string(LENGTH "${from}" fromLength)
    string(LENGTH "${to}" toLength)
    math(EXPR expected "${before} + ${count} * (${toLength} - ${fromLength})")
    if(NOT after EQUAL expected)
        message(FATAL_ERROR "patch_fdc: expected ${count} times in fdc.cpp:\n${from}")
    endif()
    set(source "${patched}" PARENT_SCOPE)
endfunction()

fdc_replace(
    "#include \"z80.h\"\n"
    "#include \"z80.h\"\n#include \"cpcdisk.h\"\n"
    1)
fdc_replace(
    "active_track = &active_drive->track[active_drive->current_track][side];"
    "active_track = cpcdisk_track(active_drive, active_drive->current_track, side);"
    6)

# A sector that came from the CPC is in the cached track: cpcdisk saves it.
fdc_replace(
    "if (--FDC.buffer_count == 0) { // processed all data?"
    "if (--FDC.buffer_count == 0) { // processed all data?
               if (!(FDC.flags & SCAN_flag) && FDC.command[CMD_CODE] != 0x4d) {
                  cpcdisk_written();
               }"
    1)
# A sector of which the image holds only a part, or nothing, cannot be
# written: the rest would go into the sectors after it.
fdc_replace(
    "if (sector) { // sector found
      int sector_size;

      sector->flags[0] = 0;"
    "if (sector && sector->total_size >= (dword)(128 << (FDC.command[CMD_N] & 7))) {
      int sector_size;

      sector->flags[0] = 0;"
    1)
# Formatting: cpcdisk lays the track out in its buffer. Caprice32's code for
# it, with new and delete, is never reached.
fdc_replace(
    "else if (FDC.command[CMD_CODE] == 0x4d) { // write ID command?"
    "else if (FDC.command[CMD_CODE] == 0x4d) { // write ID command?
                  if (!cpcdisk_format(pbGPBuffer, FDC.command[CMD_H],
                                      FDC.command[CMD_C], FDC.command[CMD_R],
                                      FDC.command[CMD_N])) {
                     FDC.result[RES_ST0] |= 0x40; // AT
                     FDC.result[RES_ST1] |= 0x02; // Not Writable
                  }
                  memcpy(&FDC.result[RES_C], FDC.buffer_endptr - 4, 4);
                  FDC.result[RES_N] = FDC.command[CMD_C];
                  FDC.phase = RESULT_PHASE;
               }
               else if (false) {"
    1)
# No sectors: take one ID, then cpcdisk_format refuses.
fdc_replace(
    "FDC.buffer_count = FDC.command[CMD_H] << 2;"
    "FDC.buffer_count = (FDC.command[CMD_H] ? FDC.command[CMD_H] : 1) << 2;"
    1)

file(WRITE "${FDC_PATCHED}" "${source}")
