#include "core/hap.hpp"

#include <snappy.h>

#define STB_DXT_IMPLEMENTATION
#include <stb_dxt.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace pm::hap {

namespace {

constexpr uint8_t kCompNone = 0xA;
constexpr uint8_t kCompSnappy = 0xB;
constexpr uint8_t kCompComplex = 0xC;

constexpr uint8_t kFmtDxt1 = 0xB;
constexpr uint8_t kFmtDxt5 = 0xE;
constexpr uint8_t kFmtYCoCg5 = 0xF;

constexpr uint8_t kSecDecodeInstructions = 0x01;
constexpr uint8_t kSecCompressors = 0x02;
constexpr uint8_t kSecSizes = 0x03;
constexpr uint8_t kSecOffsets = 0x04;

// No frame is this big (an 8K DXT5 texture is 32 MB).
constexpr size_t kMaxTexture = size_t(1) << 30;

struct Section {
	uint8_t type = 0;
	const uint8_t *data = nullptr;
	size_t size = 0;
};

uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// Reads a section header at `p` and moves `p` past the section.
bool readSection(const uint8_t *&p, const uint8_t *end, Section &s, std::string &error)
{
	if (end - p < 4) {
		error = "truncated section header";
		return false;
	}
	size_t size = (size_t)p[0] | (size_t)p[1] << 8 | (size_t)p[2] << 16;
	s.type = p[3];
	p += 4;
	if (size == 0) {
		if (end - p < 4) {
			error = "truncated section header";
			return false;
		}
		size = le32(p);
		p += 4;
	}
	if (size > (size_t)(end - p)) {
		error = "section runs past the end of the frame";
		return false;
	}
	s.data = p;
	s.size = size;
	p += size;
	return true;
}

void writeSection(std::vector<uint8_t> &out, uint8_t type, size_t size)
{
	if (size <= 0xFFFFFF) {
		out.push_back((uint8_t)size);
		out.push_back((uint8_t)(size >> 8));
		out.push_back((uint8_t)(size >> 16));
	} else {
		out.insert(out.end(), {0, 0, 0});
	}
	out.push_back(type);
	if (size > 0xFFFFFF) {
		for (int i = 0; i < 4; ++i) {
			out.push_back((uint8_t)(size >> (8 * i)));
		}
	}
}

// Appends the unpacked bytes of one second-stage block.
bool unpack(uint8_t compressor, const uint8_t *data, size_t size, size_t limit, std::vector<uint8_t> &out,
	    std::string &error)
{
	if (compressor == kCompNone) {
		if (out.size() + size > limit) {
			error = "texture larger than expected";
			return false;
		}
		out.insert(out.end(), data, data + size);
		return true;
	}
	if (compressor != kCompSnappy) {
		error = "unknown second-stage compressor";
		return false;
	}
	size_t n = 0;
	if (!snappy::GetUncompressedLength((const char *)data, size, &n)) {
		error = "bad Snappy data";
		return false;
	}
	if (out.size() + n > limit) {
		error = "texture larger than expected";
		return false;
	}
	const size_t at = out.size();
	out.resize(at + n);
	if (!snappy::RawUncompress((const char *)data, size, (char *)out.data() + at)) {
		error = "bad Snappy data";
		return false;
	}
	return true;
}

uint8_t formatCode(Format f)
{
	switch (f) {
	case Format::Dxt1:
		return kFmtDxt1;
	case Format::Dxt5:
		return kFmtDxt5;
	case Format::YCoCg5:
		return kFmtYCoCg5;
	}
	return kFmtDxt1;
}

} // namespace

const char *formatName(Format format)
{
	switch (format) {
	case Format::Dxt1:
		return "DXT1";
	case Format::Dxt5:
		return "DXT5";
	case Format::YCoCg5:
		return "YCoCg-DXT5";
	}
	return "?";
}

const char *formatLabel(Format format)
{
	switch (format) {
	case Format::Dxt1:
		return "Hap";
	case Format::Dxt5:
		return "Hap Alpha";
	case Format::YCoCg5:
		return "Hap Q";
	}
	return "?";
}

size_t blockBytes(Format format)
{
	return format == Format::Dxt1 ? 8 : 16;
}

size_t rowBytes(Format format, uint32_t width)
{
	return (size_t)(alignTo4(width) / 4) * blockBytes(format);
}

size_t textureBytes(Format format, uint32_t width, uint32_t height)
{
	return rowBytes(format, width) * (alignTo4(height) / 4);
}

// --- Parsing -----------------------------------------------------------------

bool parseFrame(const uint8_t *data, size_t size, size_t expected, Format &format, std::vector<uint8_t> &texture,
		std::string &error)
{
	texture.clear();
	const uint8_t *p = data;
	const uint8_t *end = data + size;
	Section top;
	if (!readSection(p, end, top, error)) {
		return false;
	}
	switch (top.type & 0x0F) {
	case kFmtDxt1:
		format = Format::Dxt1;
		break;
	case kFmtDxt5:
		format = Format::Dxt5;
		break;
	case kFmtYCoCg5:
		format = Format::YCoCg5;
		break;
	default: {
		char text[64];
		std::snprintf(text, sizeof(text), "unsupported HAP texture format 0x%X", top.type & 0x0F);
		error = text;
		return false;
	}
	}
	const size_t limit = expected ? expected : kMaxTexture;
	const uint8_t compressor = top.type >> 4;

	if (compressor == kCompNone || compressor == kCompSnappy) {
		if (!unpack(compressor, top.data, top.size, limit, texture, error)) {
			return false;
		}
	} else if (compressor == kCompComplex) {
		const uint8_t *q = top.data;
		const uint8_t *topEnd = top.data + top.size;
		Section instructions;
		if (!readSection(q, topEnd, instructions, error)) {
			return false;
		}
		if (instructions.type != kSecDecodeInstructions) {
			error = "missing decode instructions";
			return false;
		}
		// The decode instructions hold a table per chunk property.
		Section compressors, sizes, offsets;
		const uint8_t *r = instructions.data;
		const uint8_t *rEnd = instructions.data + instructions.size;
		while (r < rEnd) {
			Section s;
			if (!readSection(r, rEnd, s, error)) {
				return false;
			}
			if (s.type == kSecCompressors) {
				compressors = s;
			} else if (s.type == kSecSizes) {
				sizes = s;
			} else if (s.type == kSecOffsets) {
				offsets = s;
			}
		}
		const size_t chunks = compressors.size;
		if (chunks == 0 || !compressors.data || sizes.size != 4 * chunks ||
		    (offsets.data && offsets.size != 4 * chunks)) {
			error = "bad chunk tables";
			return false;
		}
		const size_t dataSize = (size_t)(topEnd - q);
		size_t running = 0;
		for (size_t i = 0; i < chunks; ++i) {
			const size_t chunkSize = le32(sizes.data + 4 * i);
			const size_t offset = offsets.data ? le32(offsets.data + 4 * i) : running;
			if (offset > dataSize || chunkSize > dataSize - offset) {
				error = "chunk runs past the end of the frame";
				return false;
			}
			running = offset + chunkSize;
			if (!unpack(compressors.data[i], q + offset, chunkSize, limit, texture, error)) {
				return false;
			}
		}
	} else {
		error = "unknown second-stage compressor";
		return false;
	}
	if (expected && texture.size() != expected) {
		error = "texture is " + std::to_string(texture.size()) + " bytes, expected " + std::to_string(expected);
		return false;
	}
	return true;
}

// --- Packing -----------------------------------------------------------------

std::vector<uint8_t> packFrame(Format format, const uint8_t *texture, size_t size, bool useSnappy, int chunks)
{
	std::vector<uint8_t> out;
	const uint8_t fmt = formatCode(format);
	auto packBlock = [&](const uint8_t *src, size_t n, uint8_t &compressor, std::vector<uint8_t> &packed) {
		compressor = kCompNone;
		if (useSnappy) {
			packed.resize(snappy::MaxCompressedLength(n));
			size_t length = 0;
			snappy::RawCompress((const char *)src, n, (char *)packed.data(), &length);
			if (length < n) {
				packed.resize(length);
				compressor = kCompSnappy;
				return;
			}
		}
		packed.assign(src, src + n);
	};

	if (chunks <= 1) {
		uint8_t compressor;
		std::vector<uint8_t> packed;
		packBlock(texture, size, compressor, packed);
		out.reserve(packed.size() + 8);
		writeSection(out, (uint8_t)(compressor << 4 | fmt), packed.size());
		out.insert(out.end(), packed.begin(), packed.end());
		return out;
	}

	// Complex: chunks of equal size (the last may be shorter), each packed
	// on its own, behind a decode instructions section.
	const size_t chunkSize = (size + (size_t)chunks - 1) / (size_t)chunks;
	std::vector<uint8_t> compressors, sizes, data;
	for (size_t at = 0; at < size; at += chunkSize) {
		uint8_t compressor;
		std::vector<uint8_t> packed;
		packBlock(texture + at, std::min(chunkSize, size - at), compressor, packed);
		compressors.push_back(compressor);
		for (int i = 0; i < 4; ++i) {
			sizes.push_back((uint8_t)(packed.size() >> (8 * i)));
		}
		data.insert(data.end(), packed.begin(), packed.end());
	}
	std::vector<uint8_t> instructions;
	writeSection(instructions, kSecCompressors, compressors.size());
	instructions.insert(instructions.end(), compressors.begin(), compressors.end());
	writeSection(instructions, kSecSizes, sizes.size());
	instructions.insert(instructions.end(), sizes.begin(), sizes.end());

	std::vector<uint8_t> payload;
	writeSection(payload, kSecDecodeInstructions, instructions.size());
	payload.insert(payload.end(), instructions.begin(), instructions.end());
	payload.insert(payload.end(), data.begin(), data.end());
	writeSection(out, (uint8_t)(kCompComplex << 4 | fmt), payload.size());
	out.insert(out.end(), payload.begin(), payload.end());
	return out;
}

// --- Compression -----------------------------------------------------------------

namespace {

// Scaled YCoCg (Waveren): Y in alpha, Co and Cg in red and green, scaled up
// by 1, 2 or 4 per block where they are small, with the scale in blue. The
// shader undoes it.
void toYCoCg(uint8_t block[64])
{
	int co[16], cg[16], y[16];
	int most = 0;
	for (int i = 0; i < 16; ++i) {
		const int r = block[4 * i], g = block[4 * i + 1], b = block[4 * i + 2];
		y[i] = (r + 2 * g + b + 2) / 4;
		co[i] = (r - b) / 2;
		cg[i] = (2 * g - r - b) / 4;
		most = std::max({most, std::abs(co[i]), std::abs(cg[i])});
	}
	const int scale = most < 32 ? 4 : most < 64 ? 2 : 1;
	for (int i = 0; i < 16; ++i) {
		block[4 * i] = (uint8_t)std::clamp(co[i] * scale + 128, 0, 255);
		block[4 * i + 1] = (uint8_t)std::clamp(cg[i] * scale + 128, 0, 255);
		block[4 * i + 2] = (uint8_t)((scale - 1) * 8);
		block[4 * i + 3] = (uint8_t)y[i];
	}
}

void compressRows(Format format, const uint8_t *rgba, uint32_t width, uint32_t height, size_t stride, uint8_t *out,
		  uint32_t firstRow, uint32_t lastRow)
{
	const uint32_t blocksX = alignTo4(width) / 4;
	const size_t bytes = blockBytes(format);
	for (uint32_t by = firstRow; by < lastRow; ++by) {
		for (uint32_t bx = 0; bx < blocksX; ++bx) {
			uint8_t block[64];
			for (uint32_t y = 0; y < 4; ++y) {
				const uint32_t sy = std::min(by * 4 + y, height - 1);
				for (uint32_t x = 0; x < 4; ++x) {
					const uint32_t sx = std::min(bx * 4 + x, width - 1);
					std::memcpy(block + 4 * (4 * y + x), rgba + sy * stride + 4 * (size_t)sx, 4);
				}
			}
			if (format == Format::YCoCg5) {
				toYCoCg(block);
			} else if (format == Format::Dxt5) {
				// Straight alpha as it is.
			} else {
				for (int i = 0; i < 16; ++i) {
					block[4 * i + 3] = 255;
				}
			}
			stb_compress_dxt_block(out + ((size_t)by * blocksX + bx) * bytes, block,
					       format == Format::Dxt1 ? 0 : 1, STB_DXT_HIGHQUAL);
		}
	}
}

} // namespace

std::vector<uint8_t> compressTexture(Format format, const uint8_t *rgba, uint32_t width, uint32_t height, size_t stride,
				     int threads, void (*onThreadStart)())
{
	std::vector<uint8_t> out(textureBytes(format, width, height));
	const uint32_t blockRows = alignTo4(height) / 4;
	if (threads <= 0) {
		threads = (int)std::max(1u, std::thread::hardware_concurrency());
	}
	threads = (int)std::min<uint32_t>((uint32_t)threads, blockRows);
	if (threads <= 1) {
		if (onThreadStart) {
			onThreadStart();
		}
		compressRows(format, rgba, width, height, stride, out.data(), 0, blockRows);
		return out;
	}
	std::vector<std::thread> pool;
	for (int t = 0; t < threads; ++t) {
		const uint32_t first = blockRows * (uint32_t)t / (uint32_t)threads;
		const uint32_t last = blockRows * (uint32_t)(t + 1) / (uint32_t)threads;
		pool.emplace_back([=, &out] {
			if (onThreadStart) {
				onThreadStart();
			}
			compressRows(format, rgba, width, height, stride, out.data(), first, last);
		});
	}
	for (std::thread &t : pool) {
		t.join();
	}
	return out;
}

std::vector<uint8_t> encodeFrame(Format format, const uint8_t *rgba, uint32_t width, uint32_t height, size_t stride,
				 bool useSnappy, int threads)
{
	const std::vector<uint8_t> texture = compressTexture(format, rgba, width, height, stride, threads);
	return packFrame(format, texture.data(), texture.size(), useSnappy);
}

} // namespace pm::hap
