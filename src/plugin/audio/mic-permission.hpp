#pragma once

namespace pm::audio {

// True when the system has been told not to let this app use the microphone.
// macOS delivers silence to a refused app instead of an error, so without this
// a refused line-in looks like a quiet one. Always false elsewhere.
#ifdef __APPLE__
bool microphoneDenied();
#else
inline bool microphoneDenied()
{
	return false;
}
#endif

} // namespace pm::audio
