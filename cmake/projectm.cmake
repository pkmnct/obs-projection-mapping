# libprojectM (LGPL-2.1, MilkDrop preset renderer) for the MilkDrop source,
# with GLEW on Windows, which projectM 4.1 loads OpenGL through.
#
# projectM's CMake can't be added as a subproject here (it wants GLEW from
# find_package and sets global options), so it is built once at configure
# time into <build>/projectm, as static libraries with its own flags, and
# found from there. A changed pin or patch rebuilds it. Defines the
# pm-projectm interface target.
#
# Static linking keeps the plugin one file. LGPL-2.1 allows it in this
# GPL-3.0 plugin (LGPL-2.1 section 3 lets the code be used under the GPL).

include(FetchContent)

set(_pm_projectm_tag v4.1.8)
set(_pm_glew_tag glew-cmake-2.3.1)
set(_pm_projectm_root "${CMAKE_BINARY_DIR}/projectm")
set(_pm_projectm_prefix "${_pm_projectm_root}/install")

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
set(_pm_projectm_stamp_text "${_pm_projectm_tag};${_pm_glew_tag};${_pm_patch_hash};${_pm_script_hash};${CMAKE_GENERATOR};${CMAKE_OSX_ARCHITECTURES};${CMAKE_OSX_DEPLOYMENT_TARGET}")
set(_pm_projectm_stamp "${_pm_projectm_root}/built.stamp")
set(_pm_projectm_old_stamp "")
if(EXISTS "${_pm_projectm_stamp}")
  file(READ "${_pm_projectm_stamp}" _pm_projectm_old_stamp)
endif()

function(_pm_build_external name source binary)
  set(_generator_args -G "${CMAKE_GENERATOR}")
  if(CMAKE_GENERATOR_PLATFORM)
    list(APPEND _generator_args -A "${CMAKE_GENERATOR_PLATFORM}")
  endif()
  if(CMAKE_GENERATOR_TOOLSET)
    list(APPEND _generator_args -T "${CMAKE_GENERATOR_TOOLSET}")
  endif()
  message(STATUS "Building ${name} (once; takes a few minutes)")
  execute_process(
    COMMAND ${CMAKE_COMMAND} -S "${source}" -B "${binary}" ${_generator_args}
            -DCMAKE_BUILD_TYPE=Release
            -DCMAKE_INSTALL_PREFIX=${_pm_projectm_prefix}
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5
            "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
            "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
            ${ARGN}
    RESULT_VARIABLE _result
    OUTPUT_FILE "${binary}-configure.log"
    ERROR_FILE "${binary}-configure.log"
  )
  if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Configuring ${name} failed; see ${binary}-configure.log")
  endif()
  execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${binary}" --config Release --target install --parallel
    RESULT_VARIABLE _result
    OUTPUT_FILE "${binary}-build.log"
    ERROR_FILE "${binary}-build.log"
  )
  if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Building ${name} failed; see ${binary}-build.log")
  endif()
endfunction()

if(NOT _pm_projectm_old_stamp STREQUAL _pm_projectm_stamp_text)
  file(REMOVE_RECURSE "${_pm_projectm_root}")
  file(MAKE_DIRECTORY "${_pm_projectm_root}")
  set(_pm_glew_args "")
  if(WIN32)
    _pm_build_external(GLEW "${glew_src_SOURCE_DIR}" "${_pm_projectm_root}/glew-build"
                       -Dglew-cmake_BUILD_SHARED=OFF -DONLY_LIBS=ON)
    # projectM's FindGLEW must not see glew-cmake's config package (it
    # has other target names): point it at the files.
    file(REMOVE_RECURSE "${_pm_projectm_prefix}/lib/cmake/glew")
    # GLEW_STATIC: projectM's sources must not import GLEW from a DLL.
    set(_pm_glew_args -DGLEW_USE_STATIC_LIBS=ON "-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /EHsc /DGLEW_STATIC" "-DGLEW_INCLUDE_DIR=${_pm_projectm_prefix}/include"
                      "-DGLEW_STATIC_LIBRARY_RELEASE=${_pm_projectm_prefix}/lib/glew.lib")
  endif()
  _pm_build_external(projectM "${projectm_src_SOURCE_DIR}" "${_pm_projectm_root}/projectm-build"
                     -DBUILD_SHARED_LIBS=OFF -DENABLE_PLAYLIST=OFF -DBUILD_TESTING=OFF -DENABLE_SDL_UI=OFF
                     -DENABLE_SYSTEM_PROJECTM_EVAL=OFF -DENABLE_SYSTEM_GLM=OFF ${_pm_glew_args})
  file(WRITE "${_pm_projectm_stamp}" "${_pm_projectm_stamp_text}")
endif()

if(WIN32)
  set(_pm_projectm_lib "${_pm_projectm_prefix}/lib/libprojectM-4.lib")
else()
  set(_pm_projectm_lib "${_pm_projectm_prefix}/lib/libprojectM-4.a")
endif()
if(NOT EXISTS "${_pm_projectm_lib}")
  message(FATAL_ERROR "libprojectM was not built (${_pm_projectm_lib}); delete ${_pm_projectm_root} and configure again")
endif()

add_library(pm-projectm INTERFACE)
target_include_directories(pm-projectm SYSTEM INTERFACE "${_pm_projectm_prefix}/include")
target_compile_definitions(pm-projectm INTERFACE PROJECTM_STATIC_DEFINE)
target_link_libraries(pm-projectm INTERFACE "${_pm_projectm_lib}")
if(WIN32)
  target_compile_definitions(pm-projectm INTERFACE GLEW_STATIC)
  target_link_libraries(pm-projectm INTERFACE "${_pm_projectm_prefix}/lib/glew.lib" opengl32)
elseif(APPLE)
  target_compile_definitions(pm-projectm INTERFACE GL_SILENCE_DEPRECATION)
  target_link_libraries(pm-projectm INTERFACE "-framework OpenGL")
endif()
