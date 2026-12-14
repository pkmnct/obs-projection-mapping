// Not yet built or run on macOS: written alongside the Windows context for
// the prototype (see docs/milkdrop-exploration.md).

#include "plugin/visualizer/gl-context.hpp"

#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>

namespace pm::viz {

namespace {

class CglContext : public GlContext {
public:
	~CglContext() override
	{
		if (context_) {
			if (CGLGetCurrentContext() == context_) {
				CGLSetCurrentContext(nullptr);
			}
			CGLReleaseContext(context_);
		}
	}

	bool init(std::string &error)
	{
		const CGLPixelFormatAttribute attribs[] = {
			kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core, // gives 4.1 core
			kCGLPFAColorSize,     (CGLPixelFormatAttribute)24,
			kCGLPFAAlphaSize,     (CGLPixelFormatAttribute)8,
			kCGLPFAAccelerated,   kCGLPFAAllowOfflineRenderers,
			(CGLPixelFormatAttribute)0,
		};
		CGLPixelFormatObj format = nullptr;
		GLint count = 0;
		if (CGLChoosePixelFormat(attribs, &format, &count) != kCGLNoError || !format) {
			error = "no OpenGL 3.2+ core pixel format";
			return false;
		}
		const CGLError result = CGLCreateContext(format, nullptr, &context_);
		CGLReleasePixelFormat(format);
		if (result != kCGLNoError || !context_) {
			error = "CGLCreateContext failed";
			return false;
		}
		if (!makeCurrent()) {
			error = "CGLSetCurrentContext failed";
			return false;
		}
		return true;
	}

	bool makeCurrent() override { return CGLSetCurrentContext(context_) == kCGLNoError; }
	void doneCurrent() override { CGLSetCurrentContext(nullptr); }

private:
	CGLContextObj context_ = nullptr;
};

} // namespace

std::unique_ptr<GlContext> GlContext::create(std::string &error)
{
	auto context = std::make_unique<CglContext>();
	if (!context->init(error)) {
		return nullptr;
	}
	return context;
}

void GlContext::pumpMessages() {}

std::string GlContext::describeCurrent()
{
	auto text = [](GLenum name) {
		const auto *s = reinterpret_cast<const char *>(glGetString(name));
		return std::string(s ? s : "?");
	};
	return text(GL_VENDOR) + " / " + text(GL_RENDERER) + " / " + text(GL_VERSION);
}

} // namespace pm::viz
