# Applied to the fetched libremidi v5.4.3 (PATCH_COMMAND): its WinMM backend
# drops MIDI Start, Continue and Stop (and Reset) because its message length
# table gives them 0 bytes, so MIDI clock can't follow transport on Windows.
# Upstream fixed it after the release (celtera/libremidi 4326a47, "winmm:
# stop dropping Start, Continue, Stop, Tune Request and Reset"). Drop this
# when the pin moves to a release that has the fix.
#
# A plain text replacement, so running it again changes nothing.

set(_file "${SOURCE_DIR}/include/libremidi/backends/winmm/midi_in.hpp")
file(READ "${_file}" _text)
set(_old "    else if (status == 0xF8)\n      return 1;")
set(_new "    else if (status == 0xF8 || status == 0xFA || status == 0xFB || status == 0xFC || status == 0xFF)\n      return 1;\n    else if (status == 0xF6)\n      return 1;")
string(FIND "${_text}" "${_new}" _done)
if(_done EQUAL -1)
  string(FIND "${_text}" "${_old}" _at)
  if(_at EQUAL -1)
    message(FATAL_ERROR "patch-libremidi.cmake: the WinMM message length table changed; update or drop this patch")
  endif()
  string(REPLACE "${_old}" "${_new}" _text "${_text}")
  file(WRITE "${_file}" "${_text}")
endif()
