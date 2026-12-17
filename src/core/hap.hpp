#pragma once

// HAP video frames (https://github.com/Vidvox/hap): a GPU texture (DXT/BC
// blocks) per frame, optionally Snappy-packed. Parsing and encoding here
// need neither FFmpeg nor OBS, so tests run on them directly.
//
// A HAP frame is one section: a 3-byte little-endian size and a type byte
// (an 8-byte header with a 4-byte size if the 3-byte size is 0). The type
// byte's high nibble is the second-stage compressor and its low nibble the
// texture format:
//
//   compressor  0xA none, 0xB Snappy, 0xC complex (the texture is cut into
//               chunks, each packed on its own, described by a decode
//               instructions section; chunks decode in parallel)
//   format      0xB RGB DXT1 (Hap), 0xE RGBA DXT5 (Hap Alpha), 0xF scaled
//               YCoCg DXT5 (Hap Q). Others (alpha-only BC4, BC7, multi
//               texture) are not played here.
//
// Textures are stored top row first, in dimensions rounded up to 4.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pm::hap {

enum class Format {
	Dxt1,   // Hap: RGB, 4 bits a pixel
	Dxt5,   // Hap Alpha: RGBA, 8 bits a pixel
	YCoCg5, // Hap Q: scaled YCoCg in DXT5, 8 bits a pixel; needs a shader to show
};

const char *formatName(Format format);
// "Hap", "Hap Alpha", "Hap Q".
const char *formatLabel(Format format);

constexpr uint32_t alignTo4(uint32_t n)
{
	return (n + 3u) & ~3u;
}
// Bytes of a block row and of a whole texture, for the padded size.
size_t blockBytes(Format format);
size_t rowBytes(Format format, uint32_t width);
size_t textureBytes(Format format, uint32_t width, uint32_t height);

// Unpacks `size` bytes of a HAP frame into the texture's blocks. Fails
// (with `error` set) on a truncated or malformed frame, or a format this
// does not handle. `expected` (0 = unchecked) is the texture size the
// caller wants, which a valid frame matches exactly.
bool parseFrame(const uint8_t *data, size_t size, size_t expected, Format &format, std::vector<uint8_t> &texture,
		std::string &error);

// Packs a texture into a HAP frame. `snappy` packs it when that is smaller.
// Chunks > 1 cuts it into that many Snappy chunks (complex frames), which
// players can decode on several threads.
std::vector<uint8_t> packFrame(Format format, const uint8_t *texture, size_t size, bool snappy = true, int chunks = 1);

// RGBA pixels (8 bits a channel, `stride` bytes a row) to blocks, at the
// size rounded up to 4 (the edge pixels repeat). Hap drops alpha. `threads`
// 0 = all cores. `onThreadStart` runs first on each worker thread (and on
// the caller's thread when it works alone): a place to lower priority.
std::vector<uint8_t> compressTexture(Format format, const uint8_t *rgba, uint32_t width, uint32_t height,
				     size_t stride, int threads = 0, void (*onThreadStart)() = nullptr);

// A whole frame: compressTexture then packFrame.
std::vector<uint8_t> encodeFrame(Format format, const uint8_t *rgba, uint32_t width, uint32_t height, size_t stride,
				 bool snappy = true, int threads = 0);

} // namespace pm::hap
