#pragma once

// An OpenGL 3.3 core context of our own, for renderers that need OpenGL
// (projectM) whatever OBS renders with (Direct3D 11 on Windows, OpenGL or
// Metal on macOS). It has no visible surface: renderers draw into
// framebuffer objects. Made, used and destroyed on one thread, which must
// not be OBS's graphics thread when OBS itself runs on OpenGL.
//
//   Windows  WGL on a hidden window, functions loaded with GLEW
//   macOS    CGL, core profile (OpenGL 4.1)

#include <memory>
#include <string>

namespace pm::viz {

class GlContext {
public:
	// Makes the context and makes it current on this thread; null (with
	// `error` set) if the system can't.
	static std::unique_ptr<GlContext> create(std::string &error);
	virtual ~GlContext() = default;

	virtual bool makeCurrent() = 0;
	virtual void doneCurrent() = 0;
	// Handles the context thread's window messages (Windows: its hidden
	// window must answer broadcasts). Call often, also while idle.
	static void pumpMessages();
	// "vendor / renderer / version", for the log.
	static std::string describeCurrent();
};

} // namespace pm::viz
