#include "plugin/output-window-platform.hpp"

#import <Cocoa/Cocoa.h>

namespace pm::platform {

bool pinOutputWindow(WId winId, bool topmost)
{
	NSView *view = (__bridge NSView *)reinterpret_cast<void *>(winId);
	NSWindow *window = view.window;
	if (!window) {
		return false;
	}

	// Qt::Tool panels hide when the app loses focus, which is always the
	// case while the user is working in another app with projectors on.
	window.hidesOnDeactivate = NO;
	window.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
				    NSWindowCollectionBehaviorFullScreenAuxiliary |
				    NSWindowCollectionBehaviorStationary;
	window.canHide = NO;
	window.hasShadow = NO;
	window.opaque = YES;
	window.backgroundColor = NSColor.blackColor;

	// Above the menu bar and Dock, which would otherwise clip the window and
	// stay visible on the projector. Previews are ordinary windows.
	window.level = topmost ? NSMainMenuWindowLevel + 1 : NSNormalWindowLevel;
	if (window.screen) {
		[window setFrame:window.screen.frame display:YES];
	}
	[window orderFrontRegardless];
	return true;
}

} // namespace pm::platform
