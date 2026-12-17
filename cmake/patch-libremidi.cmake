# Applied to the fetched libremidi v5.4.3 (PATCH_COMMAND). Two plain text
# replacements, so running it again changes nothing.
#
# 1. Its WinMM backend
# drops MIDI Start, Continue and Stop (and Reset) because its message length
# table gives them 0 bytes, so MIDI clock can't follow transport on Windows.
# Upstream fixed it after the release (celtera/libremidi 4326a47, "winmm:
# stop dropping Start, Continue, Stop, Tune Request and Reset"). Drop this
# when the pin moves to a release that has the fix.
#
# 2. MSVC 19.52 (Visual Studio 2026) fails on system_error2.hpp: evaluating
# the noexcept clauses of default_error_constructors' function templates
# inside a constexpr function, it reports T as undeclared. The clauses only
# describe the functions, which are stored as plain (not noexcept) function
# pointers, so dropping them changes nothing else. Drop this when a release
# builds with that compiler.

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

set(_file "${SOURCE_DIR}/include/libremidi/system_error2.hpp")
file(READ "${_file}" _text)
# A checkout with core.autocrlf has CRLF line ends.
string(REPLACE "\r\n" "\n" _text "${_text}")
set(_old_copy "copy_constructor(const error& e) noexcept(\n      std::is_nothrow_copy_constructible<T>::value\n      && std::is_nothrow_move_constructible<T>::value\n      )\n")
set(_old_move "move_constructor(error&& e) noexcept(\n      std::is_nothrow_move_constructible<T>::value\n      )\n")
set(_new_copy "copy_constructor(const error& e)\n")
set(_new_move "move_constructor(error&& e)\n")
set(_changed FALSE)
foreach(_part IN ITEMS copy move)
  string(FIND "${_text}" "${_old_${_part}}" _at)
  if(NOT _at EQUAL -1)
    string(REPLACE "${_old_${_part}}" "${_new_${_part}}" _text "${_text}")
    set(_changed TRUE)
  else()
    string(FIND "${_text}" "${_new_${_part}}" _done)
    if(_done EQUAL -1)
      message(FATAL_ERROR "patch-libremidi.cmake: default_error_constructors changed (${_part}); update or drop this patch")
    endif()
  endif()
endforeach()
if(_changed)
  file(WRITE "${_file}" "${_text}")
endif()
