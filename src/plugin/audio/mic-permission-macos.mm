#include "plugin/audio/mic-permission.hpp"

#import <AVFoundation/AVFoundation.h>

namespace pm::audio {

bool microphoneDenied()
{
	// Only reads the current answer: it never shows the system's prompt.
	const AVAuthorizationStatus status = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
	return status == AVAuthorizationStatusDenied || status == AVAuthorizationStatusRestricted;
}

} // namespace pm::audio
