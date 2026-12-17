# Applied to the fetched libprojectM v4.1.8: draw the final image into the
# framebuffer that was bound when projectm_opengl_render_frame was called,
# instead of always into framebuffer 0 (the window). The plugin renders
# into a texture of its own and has no window to draw into. Upstream master
# adds projectm_opengl_render_frame_fbo for this; drop the patch when the
# pin moves to a release that has it.
#
# A plain text replacement, so running it again changes nothing.

set(_file "${SOURCE_DIR}/src/libprojectM/ProjectM.cpp")
file(READ "${_file}" _text)
# A checkout with core.autocrlf has CRLF line ends.
string(REPLACE "\r\n" "\n" _text "${_text}")

set(_marker "pmTargetFramebuffer")
string(FIND "${_text}" "${_marker}" _done)
if(NOT _done EQUAL -1)
  return()
endif()

set(_old_head "void ProjectM::RenderFrame()\n{\n")
set(_new_head "void ProjectM::RenderFrame()\n{\n    GLint pmTargetFramebuffer = 0;\n    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &pmTargetFramebuffer);\n")
set(_old_bind "glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);\n    glViewport(0, 0, renderContext.viewportSizeX")
set(_new_bind "glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(pmTargetFramebuffer));\n    glViewport(0, 0, renderContext.viewportSizeX")

foreach(_part IN ITEMS head bind)
  string(FIND "${_text}" "${_old_${_part}}" _at)
  if(_at EQUAL -1)
    message(FATAL_ERROR "patch-projectm.cmake: ProjectM::RenderFrame changed (${_part}); update or drop this patch")
  endif()
  string(REPLACE "${_old_${_part}}" "${_new_${_part}}" _text "${_text}")
endforeach()
file(WRITE "${_file}" "${_text}")
