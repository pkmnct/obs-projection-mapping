// HAP frame parsing and packing: hand-built frames for every container
// variant (plain, Snappy, complex chunks, long section headers), malformed
// ones, and an encode/decode round trip through a reference DXT decoder.

#include "core/hap.hpp"

#include <snappy.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace pm::hap;
using Bytes = std::vector<uint8_t>;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("hap-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

// --- Builders ----------------------------------------------------------------

static void section(Bytes &out, uint8_t type, const Bytes &payload, bool longHeader = false)
{
	if (longHeader) {
		out.insert(out.end(), {0, 0, 0, type});
		for (int i = 0; i < 4; ++i) {
			out.push_back((uint8_t)(payload.size() >> (8 * i)));
		}
	} else {
		out.push_back((uint8_t)payload.size());
		out.push_back((uint8_t)(payload.size() >> 8));
		out.push_back((uint8_t)(payload.size() >> 16));
		out.push_back(type);
	}
	out.insert(out.end(), payload.begin(), payload.end());
}

static Bytes snap(const Bytes &raw)
{
	std::string packed;
	snappy::Compress((const char *)raw.data(), raw.size(), &packed);
	return Bytes(packed.begin(), packed.end());
}

static Bytes pattern(size_t n)
{
	Bytes b(n);
	for (size_t i = 0; i < n; ++i) {
		b[i] = (uint8_t)((i * 7 + i / 13) & 0xFF);
	}
	return b;
}

static Bytes le32(uint32_t v)
{
	return {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
}

// --- Reference decoders ------------------------------------------------------

struct Rgba {
	int r, g, b, a;
};

static Rgba rgb565(uint16_t c)
{
	const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
	return {(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255};
}

static void decodeColorBlock(const uint8_t *p, Rgba out[16])
{
	const uint16_t c0 = (uint16_t)(p[0] | p[1] << 8), c1 = (uint16_t)(p[2] | p[3] << 8);
	Rgba pal[4] = {rgb565(c0), rgb565(c1), {}, {}};
	if (c0 > c1) {
		pal[2] = {(2 * pal[0].r + pal[1].r) / 3, (2 * pal[0].g + pal[1].g) / 3, (2 * pal[0].b + pal[1].b) / 3, 255};
		pal[3] = {(pal[0].r + 2 * pal[1].r) / 3, (pal[0].g + 2 * pal[1].g) / 3, (pal[0].b + 2 * pal[1].b) / 3, 255};
	} else {
		pal[2] = {(pal[0].r + pal[1].r) / 2, (pal[0].g + pal[1].g) / 2, (pal[0].b + pal[1].b) / 2, 255};
		pal[3] = {0, 0, 0, 0};
	}
	const uint32_t bits = (uint32_t)(p[4] | p[5] << 8 | p[6] << 16 | (uint32_t)p[7] << 24);
	for (int i = 0; i < 16; ++i) {
		out[i] = pal[(bits >> (2 * i)) & 3];
	}
}

static void decodeAlphaBlock(const uint8_t *p, int out[16])
{
	int a[8] = {p[0], p[1]};
	if (a[0] > a[1]) {
		for (int i = 1; i < 7; ++i) {
			a[1 + i] = ((7 - i) * a[0] + i * a[1]) / 7;
		}
	} else {
		for (int i = 1; i < 5; ++i) {
			a[1 + i] = ((5 - i) * a[0] + i * a[1]) / 5;
		}
		a[6] = 0;
		a[7] = 255;
	}
	uint64_t bits = 0;
	for (int i = 0; i < 6; ++i) {
		bits |= (uint64_t)p[2 + i] << (8 * i);
	}
	for (int i = 0; i < 16; ++i) {
		out[i] = a[(bits >> (3 * i)) & 7];
	}
}

// The texture as RGBA, `width` x `height` (the padding dropped). YCoCg is
// converted the way the Clip source's shader does.
static Bytes decodeTexture(Format format, const Bytes &tex, uint32_t width, uint32_t height)
{
	Bytes out((size_t)width * height * 4);
	const uint32_t blocksX = alignTo4(width) / 4;
	for (uint32_t y = 0; y < height; ++y) {
		for (uint32_t x = 0; x < width; ++x) {
			const size_t block = ((size_t)(y / 4) * blocksX + x / 4) * blockBytes(format);
			const uint8_t *p = tex.data() + block;
			const int i = (int)(4 * (y % 4) + x % 4);
			Rgba c[16];
			int alpha[16];
			Rgba px;
			if (format == Format::Dxt1) {
				decodeColorBlock(p, c);
				px = c[i];
			} else {
				decodeAlphaBlock(p, alpha);
				decodeColorBlock(p + 8, c);
				px = c[i];
				px.a = alpha[i];
				if (format == Format::YCoCg5) {
					const float scale = 1.0f / ((float)px.b / 8.0f + 1.0f);
					const float Y = (float)px.a;
					const float co = ((float)px.r - 128.0f) * scale;
					const float cg = ((float)px.g - 128.0f) * scale;
					auto clamp = [](float v) { return std::clamp((int)std::lround(v), 0, 255); };
					px = {clamp(Y + co - cg), clamp(Y + cg), clamp(Y - co - cg), 255};
				}
			}
			uint8_t *o = out.data() + ((size_t)y * width + x) * 4;
			o[0] = (uint8_t)px.r;
			o[1] = (uint8_t)px.g;
			o[2] = (uint8_t)px.b;
			o[3] = (uint8_t)px.a;
		}
	}
	return out;
}

// --- Tests -------------------------------------------------------------------

static void testSizes()
{
	CHECK(blockBytes(Format::Dxt1) == 8);
	CHECK(blockBytes(Format::Dxt5) == 16);
	CHECK(blockBytes(Format::YCoCg5) == 16);
	CHECK(alignTo4(1) == 4 && alignTo4(4) == 4 && alignTo4(1081) == 1084);
	CHECK(rowBytes(Format::Dxt1, 1920) == 3840);
	CHECK(textureBytes(Format::Dxt1, 1920, 1080) == 1920 * 1080 / 2);
	CHECK(textureBytes(Format::Dxt5, 1920, 1080) == 1920 * 1080);
	// Rounded up to whole blocks: 30x18 is 8x5 blocks.
	CHECK(textureBytes(Format::Dxt5, 30, 18) == 8 * 5 * 16);
}

static void testContainers()
{
	const Bytes tex = pattern(8 * 6); // 6 DXT1 blocks
	Format format;
	Bytes out;
	std::string error;

	Bytes frame;
	section(frame, 0xAB, tex);
	CHECK(parseFrame(frame.data(), frame.size(), tex.size(), format, out, error));
	CHECK(format == Format::Dxt1 && out == tex);

	frame.clear();
	section(frame, 0xBB, snap(tex));
	CHECK(parseFrame(frame.data(), frame.size(), 0, format, out, error));
	CHECK(format == Format::Dxt1 && out == tex);

	frame.clear();
	section(frame, 0xAE, tex);
	CHECK(parseFrame(frame.data(), frame.size(), 0, format, out, error) && format == Format::Dxt5);
	frame.clear();
	section(frame, 0xBF, snap(tex));
	CHECK(parseFrame(frame.data(), frame.size(), 0, format, out, error) && format == Format::YCoCg5 && out == tex);

	// The long header (a zero 3-byte size, then a 4-byte one).
	frame.clear();
	section(frame, 0xBB, snap(tex), true);
	CHECK(parseFrame(frame.data(), frame.size(), tex.size(), format, out, error) && out == tex);

	// Complex: three chunks, one Snappy, two plain, with and without offsets.
	const Bytes c0(tex.begin(), tex.begin() + 16), c1(tex.begin() + 16, tex.begin() + 40),
		c2(tex.begin() + 40, tex.end());
	const Bytes p1 = snap(c1);
	for (const bool withOffsets : {false, true}) {
		Bytes comp = {0x0A, 0x0B, 0x0A}, sizes, offsets, data;
		for (uint32_t v : {(uint32_t)c0.size(), (uint32_t)p1.size(), (uint32_t)c2.size()}) {
			const Bytes b = le32(v);
			sizes.insert(sizes.end(), b.begin(), b.end());
		}
		data.insert(data.end(), c0.begin(), c0.end());
		data.insert(data.end(), p1.begin(), p1.end());
		data.insert(data.end(), c2.begin(), c2.end());
		for (uint32_t v : {0u, (uint32_t)c0.size(), (uint32_t)(c0.size() + p1.size())}) {
			const Bytes b = le32(v);
			offsets.insert(offsets.end(), b.begin(), b.end());
		}
		Bytes tables;
		section(tables, 0x02, comp);
		section(tables, 0x03, sizes);
		if (withOffsets) {
			section(tables, 0x04, offsets);
		}
		Bytes payload;
		section(payload, 0x01, tables);
		payload.insert(payload.end(), data.begin(), data.end());
		frame.clear();
		section(frame, 0xCB, payload);
		CHECK(parseFrame(frame.data(), frame.size(), tex.size(), format, out, error));
		CHECK(out == tex);
	}
}

static void testMalformed()
{
	const Bytes tex = pattern(64);
	Format format;
	Bytes out;
	std::string error;
	Bytes frame;
	section(frame, 0xAB, tex);

	CHECK(!parseFrame(frame.data(), 3, 0, format, out, error)); // no header
	CHECK(!parseFrame(frame.data(), frame.size() - 1, 0, format, out, error)); // truncated payload
	CHECK(!parseFrame(frame.data(), frame.size(), tex.size() + 8, format, out, error)); // wrong size
	CHECK(!parseFrame(frame.data(), frame.size(), tex.size() - 8, format, out, error)); // too big for it

	Bytes alphaOnly; // BC4 (A-RGTC1) is not played
	section(alphaOnly, 0xA1, tex);
	CHECK(!parseFrame(alphaOnly.data(), alphaOnly.size(), 0, format, out, error));
	CHECK(error.find("unsupported") != std::string::npos);

	Bytes badSnappy;
	section(badSnappy, 0xBB, Bytes{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF});
	CHECK(!parseFrame(badSnappy.data(), badSnappy.size(), 0, format, out, error));

	Bytes noTables; // complex with no decode instructions
	section(noTables, 0xCB, tex);
	CHECK(!parseFrame(noTables.data(), noTables.size(), 0, format, out, error));

	Bytes badChunk; // a chunk size past the end
	{
		Bytes tables;
		section(tables, 0x02, Bytes{0x0A});
		section(tables, 0x03, le32(1000));
		Bytes payload;
		section(payload, 0x01, tables);
		payload.insert(payload.end(), tex.begin(), tex.end());
		section(badChunk, 0xCB, payload);
	}
	CHECK(!parseFrame(badChunk.data(), badChunk.size(), 0, format, out, error));

	// Nothing a damaged frame holds may crash the parser.
	for (size_t i = 0; i < frame.size(); ++i) {
		Bytes damaged = frame;
		damaged[i] ^= 0xFF;
		parseFrame(damaged.data(), damaged.size(), tex.size(), format, out, error);
	}
}

static void testPack()
{
	const Bytes tex = pattern(16 * 100);
	Format format;
	Bytes out;
	std::string error;
	for (const int chunks : {1, 2, 5, 16}) {
		for (const bool useSnappy : {false, true}) {
			const Bytes frame = packFrame(Format::Dxt5, tex.data(), tex.size(), useSnappy, chunks);
			CHECK(parseFrame(frame.data(), frame.size(), tex.size(), format, out, error));
			CHECK(format == Format::Dxt5 && out == tex);
		}
	}
	// A repetitive texture shrinks under Snappy; random-looking data stays plain.
	const Bytes flat(4096, 0x5A);
	CHECK(packFrame(Format::Dxt1, flat.data(), flat.size()).size() < 400);
	Bytes noise(4096);
	uint32_t seed = 12345;
	for (uint8_t &b : noise) {
		seed = seed * 1664525u + 1013904223u;
		b = (uint8_t)(seed >> 24);
	}
	const Bytes packed = packFrame(Format::Dxt1, noise.data(), noise.size());
	CHECK(packed.size() == noise.size() + 4 && (packed[3] >> 4) == 0xA);
	// Over 16 MB the section needs the long header.
	const Bytes big(size_t(17) << 20, 0x33);
	const Bytes bigFrame = packFrame(Format::Dxt1, big.data(), big.size(), false);
	CHECK(bigFrame[0] == 0 && bigFrame[1] == 0 && bigFrame[2] == 0 && bigFrame.size() == big.size() + 8);
	CHECK(parseFrame(bigFrame.data(), bigFrame.size(), big.size(), format, out, error));
}

// A smooth colour field with a hard edge, size not a multiple of 4.
static Bytes testImage(uint32_t w, uint32_t h)
{
	Bytes img((size_t)w * h * 4);
	for (uint32_t y = 0; y < h; ++y) {
		for (uint32_t x = 0; x < w; ++x) {
			uint8_t *p = img.data() + ((size_t)y * w + x) * 4;
			p[0] = (uint8_t)(255 * x / (w - 1));
			p[1] = (uint8_t)(255 * y / (h - 1));
			p[2] = (uint8_t)(x > w / 2 ? 200 : 40);
			p[3] = (uint8_t)(255 - 255 * x / (w - 1));
		}
	}
	return img;
}

static void testRoundTrip()
{
	const uint32_t w = 30, h = 18;
	const Bytes img = testImage(w, h);
	for (const Format format : {Format::Dxt1, Format::Dxt5, Format::YCoCg5}) {
		const Bytes frame = encodeFrame(format, img.data(), w, h, (size_t)w * 4);
		Format parsed;
		Bytes tex;
		std::string error;
		CHECK(parseFrame(frame.data(), frame.size(), textureBytes(format, w, h), parsed, tex, error));
		CHECK(parsed == format);
		const Bytes px = decodeTexture(format, tex, w, h);
		double worst = 0.0, total = 0.0;
		for (size_t i = 0; i < px.size(); ++i) {
			if (format != Format::Dxt5 && i % 4 == 3) {
				CHECK(px[i] == 255); // Hap and Hap Q are opaque
				continue;
			}
			const double d = std::abs((double)px[i] - (double)img[i]);
			worst = std::max(worst, d);
			total += d;
		}
		const double mean = total / (double)px.size();
		std::printf("  %-10s round trip: mean error %.2f, worst %.0f of 255, %zu of %zu bytes\n", formatName(format),
			    mean, worst, frame.size(), img.size());
		CHECK(mean < 4.0);
		CHECK(worst < 40.0);
	}

	// Flat colours come back exactly where the 565 grid allows.
	Bytes flat((size_t)8 * 8 * 4);
	for (size_t i = 0; i < flat.size(); i += 4) {
		flat[i] = 255, flat[i + 1] = 0, flat[i + 2] = 0, flat[i + 3] = 255;
	}
	for (const Format format : {Format::Dxt1, Format::Dxt5, Format::YCoCg5}) {
		Bytes tex = compressTexture(format, flat.data(), 8, 8, 32);
		const Bytes px = decodeTexture(format, tex, 8, 8);
		CHECK(std::abs(px[0] - 255) <= 8 && px[1] <= 8 && px[2] <= 8);
	}
}

int main()
{
	testSizes();
	testContainers();
	testMalformed();
	testPack();
	testRoundTrip();
	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("hap-tests: all passed\n");
	return 0;
}
