# libprojectM (LGPL-2.1, MilkDrop preset renderer) for the MilkDrop source,
# with GLEW on Windows, which projectM 4.1 loads OpenGL through.
#
# projectM's CMake can't be added as a subproject here (it wants GLEW from
# find_package and sets global options), so it is built once at configure
# time into <build>/projectm, as static libraries with its own flags, and
# found from there. A changed pin or patch rebuilds it. Defines the
# pm-projectm interface target.
#
# MSVC can't link a Release static library into a Debug build (different
# runtime and iterator debugging). With a multi-config generator a Debug
# build of projectM and GLEW is made as well (PM_PROJECTM_DEBUG, on by
# default there; it about doubles the one-time build); a single-config
# Debug build gets only the Debug one.
#
# Static linking keeps the plugin one file. LGPL-2.1 allows it in this
# GPL-3.0 plugin (LGPL-2.1 section 3 lets the code be used under the GPL).

include(FetchContent)

set(_pm_projectm_tag v4.1.8)
set(_pm_glew_tag glew-cmake-2.3.1)
set(_pm_projectm_root "${CMAKE_BINARY_DIR}/projectm")
set(_pm_projectm_prefix "${_pm_projectm_root}/install")
set(_pm_projectm_debug_prefix "${_pm_projectm_root}/install-debug")

get_property(_pm_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
set(_pm_need_release ON)
if(MSVC AND _pm_multi_config)
  option(PM_PROJECTM_DEBUG "Also build projectM in Debug, for Debug builds of the plugin" ON)
elseif(MSVC AND CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(PM_PROJECTM_DEBUG ON)
  set(_pm_need_release OFF)
else()
  set(PM_PROJECTM_DEBUG OFF)
endif()

FetchContent_Declare(
  projectm_src
  GIT_REPOSITORY https://github.com/projectM-visualizer/projectm.git
  GIT_TAG 4967dc003e5206d7df3ff447287f7609c47d2343 # v4.1.8
  GIT_SUBMODULES vendor/projectm-eval
  PATCH_COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR> -P ${CMAKE_CURRENT_LIST_DIR}/patch-projectm.cmake
  UPDATE_DISCONNECTED ON
  SOURCE_SUBDIR no-cmake-build
)
FetchContent_MakeAvailable(projectm_src)

if(WIN32)
  FetchContent_Declare(
    glew_src
    GIT_REPOSITORY https://github.com/Perlmint/glew-cmake.git
    GIT_TAG 2f38fcbb3b6c051130a4f624675584a11bfaaf9f # glew-cmake-2.3.1
    UPDATE_DISCONNECTED ON
    SOURCE_SUBDIR no-cmake-build
  )
  FetchContent_MakeAvailable(glew_src)
endif()

# What the build depends on: a change rebuilds it.
file(SHA256 "${CMAKE_CURRENT_LIST_DIR}/patch-projectm.cmake" _pm_patch_hash)
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" _pm_script_hash)
set(_pm_projectm_stamp_text "${_pm_projectm_tag};${_pm_glew_tag};${_pm_patch_hash};${_pm_script_hash};${CMAKE_GENERATOR};${CMAKE_OSX_ARCHITECTURES};${CMAKE_OSX_DEPLOYMENT_TARGET};${PM_PROJECTM_DEBUG};${_pm_need_release}")
set(_pm_projectm_stamp "${_pm_projectm_root}/built.stamp")
set(_pm_projectm_old_stamp "")
if(EXISTS "${_pm_projectm_stamp}")
  file(READ "${_pm_projectm_stamp}" _pm_projectm_old_stamp)
endif()

# The end of a failed step's log, in the configure output (on CI, the
# log file itself is gone with the runner).
function(_pm_show_log log)
  if(EXISTS "${log}")
    file(STRINGS "${log}" _lines)
    list(LENGTH _lines _count)
    math(EXPR _from "${_count} - 60")
    if(_from LESS 0)
      set(_from 0)
    endif()
    list(SUBLIST _lines ${_from} -1 _tail)
    list(JOIN _tail "\n" _text)
    message(STATUS "--- end of ${log} ---\n${_text}")
  endif()
endfunction()

# _pm_build_external(<name> <source> <binary> <config> <prefix> <cmake args>...)
function(_pm_build_external name source binary config prefix)
  set(_generator_args -G "${CMAKE_GENERATOR}")
  if(APPLE)
    # projectm-eval attaches one generated source to two targets, which the
    # Xcode generator's build system refuses. The dependency is built on its
    # own, so it need not use the plugin's generator.
    set(_generator_args -G "Unix Makefiles")
  endif()
  if(CMAKE_GENERATOR_PLATFORM)
    list(APPEND _generator_args -A "${CMAKE_GENERATOR_PLATFORM}")
  endif()
  if(CMAKE_GENERATOR_TOOLSET)
    list(APPEND _generator_args -T "${CMAKE_GENERATOR_TOOLSET}")
  endif()
  message(STATUS "Building ${name} (${config}; once, takes a few minutes)")
  # The logs go next to the build folder: make it first (with no folder,
  # execute_process drops the log on Windows and fails on macOS).
  get_filename_component(_log_dir "${binary}" DIRECTORY)
  file(MAKE_DIRECTORY "${_log_dir}")
  execute_process(
    COMMAND ${CMAKE_COMMAND} -S "${source}" -B "${binary}" ${_generator_args}
            -DCMAKE_BUILD_TYPE=${config}
            -DCMAKE_INSTALL_PREFIX=${prefix}
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5
            "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
            "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
            ${ARGN}
    RESULT_VARIABLE _result
    OUTPUT_FILE "${binary}-configure.log"
    ERROR_FILE "${binary}-configure.log"
  )
  if(NOT _result EQUAL 0)
    _pm_show_log("${binary}-configure.log")
    message(FATAL_ERROR "Configuring ${name} failed (${_result}); see ${binary}-configure.log")
  endif()
  execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${binary}" --config ${config} --target install --parallel
    RESULT_VARIABLE _result
    OUTPUT_FILE "${binary}-build.log"
    ERROR_FILE "${binary}-build.log"
  )
  if(NOT _result EQUAL 0)
    _pm_show_log("${binary}-build.log")
    message(FATAL_ERROR "Building ${name} failed (${_result}); see ${binary}-build.log")
  endif()
endfunction()

# Builds GLEW (Windows) and projectM for one configuration into `prefix`.
function(_pm_build_projectm config prefix)
  set(_bin "${_pm_projectm_root}/${config}")
  set(_glew_args "")
  if(WIN32)
    _pm_build_external(GLEW "${glew_src_SOURCE_DIR}" "${_bin}/glew-build" ${config} "${prefix}"
                       -Dglew-cmake_BUILD_SHARED=OFF -DONLY_LIBS=ON)
    # projectM's FindGLEW must not see glew-cmake's config package (it
    # has other target names): point it at the files.
    file(REMOVE_RECURSE "${prefix}/lib/cmake/glew")
    file(GLOB _glew_lib "${prefix}/lib/glew*.lib")
    if(NOT _glew_lib)
      message(FATAL_ERROR "GLEW (${config}) was not built; see ${_bin}/glew-build-build.log")
    endif()
    list(GET _glew_lib 0 _glew_lib)
    # GLEW_STATIC: projectM's sources must not import GLEW from a DLL.
    set(_glew_args -DGLEW_USE_STATIC_LIBS=ON "-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /EHsc /DGLEW_STATIC"
                   "-DGLEW_INCLUDE_DIR=${prefix}/include" "-DGLEW_STATIC_LIBRARY_RELEASE=${_glew_lib}"
                   "-DGLEW_STATIC_LIBRARY_DEBUG=${_glew_lib}")
  endif()
  _pm_build_external(projectM "${projectm_src_SOURCE_DIR}" "${_bin}/projectm-build" ${config} "${prefix}"
                     -DBUILD_SHARED_LIBS=OFF -DENABLE_PLAYLIST=OFF -DBUILD_TESTING=OFF -DENABLE_SDL_UI=OFF
                     -DENABLE_SYSTEM_PROJECTM_EVAL=OFF -DENABLE_SYSTEM_GLM=OFF ${_glew_args})
endfunction()

if(NOT _pm_projectm_old_stamp STREQUAL _pm_projectm_stamp_text)
  file(REMOVE_RECURSE "${_pm_projectm_root}")
  file(MAKE_DIRECTORY "${_pm_projectm_root}")
  if(_pm_need_release)
    _pm_build_projectm(Release "${_pm_projectm_prefix}")
  endif()
  if(PM_PROJECTM_DEBUG)
    _pm_build_projectm(Debug "${_pm_projectm_debug_prefix}")
  endif()
  file(WRITE "${_pm_projectm_stamp}" "${_pm_projectm_stamp_text}")
endif()

# The libraries of a prefix (projectM, then GLEW on Windows).
function(_pm_find_libs prefix out)
  if(WIN32)
    file(GLOB _pm "${prefix}/lib/libprojectM-4*.lib")
    file(GLOB _glew "${prefix}/lib/glew*.lib")
  else()
    file(GLOB _pm "${prefix}/lib/libprojectM-4*.a")
    set(_glew "")
  endif()
  if(NOT _pm OR (WIN32 AND NOT _glew))
    message(FATAL_ERROR "libprojectM was not built in ${prefix}; delete ${_pm_projectm_root} and configure again")
  endif()
  list(GET _pm 0 _pm)
  if(_glew)
    list(GET _glew 0 _glew)
  endif()
  set(${out} "${_pm}" ${_glew} PARENT_SCOPE)
endfunction()

add_library(pm-projectm INTERFACE)
target_compile_definitions(pm-projectm INTERFACE PROJECTM_STATIC_DEFINE)
if(NOT _pm_need_release)
  # Single-config Debug: only the Debug build exists.
  _pm_find_libs("${_pm_projectm_debug_prefix}" _pm_debug_libs)
  target_include_directories(pm-projectm SYSTEM INTERFACE "${_pm_projectm_debug_prefix}/include")
  target_link_libraries(pm-projectm INTERFACE ${_pm_debug_libs})
elseif(PM_PROJECTM_DEBUG)
  _pm_find_libs("${_pm_projectm_prefix}" _pm_release_libs)
  target_include_directories(pm-projectm SYSTEM INTERFACE "${_pm_projectm_prefix}/include")
  _pm_find_libs("${_pm_projectm_debug_prefix}" _pm_debug_libs)
  foreach(_lib IN LISTS _pm_release_libs)
    target_link_libraries(pm-projectm INTERFACE "$<$<NOT:$<CONFIG:Debug>>:${_lib}>")
  endforeach()
  foreach(_lib IN LISTS _pm_debug_libs)
    target_link_libraries(pm-projectm INTERFACE "$<$<CONFIG:Debug>:${_lib}>")
  endforeach()
else()
  _pm_find_libs("${_pm_projectm_prefix}" _pm_release_libs)
  target_include_directories(pm-projectm SYSTEM INTERFACE "${_pm_projectm_prefix}/include")
  target_link_libraries(pm-projectm INTERFACE ${_pm_release_libs})
endif()
if(WIN32)
  target_compile_definitions(pm-projectm INTERFACE GLEW_STATIC)
  target_link_libraries(pm-projectm INTERFACE opengl32)
elseif(APPLE)
  target_compile_definitions(pm-projectm INTERFACE GL_SILENCE_DEPRECATION)
  target_link_libraries(pm-projectm INTERFACE "-framework OpenGL")
endif()
