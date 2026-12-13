// Clip decoding against FFmpeg (no OBS frontend, no framework): encodes
// short test clips whose frame n is a flat grey of level 16 + 2n, then
// checks that the decoder and the frame cache give the frame beat lock
// asks for. Intra-only (MJPEG, ProRes) and long-GOP (H.264 with B-frames)
// clips, whole-loop and streaming caches.

#include "core/clip.hpp"
#include "plugin/clip/clip-analyzer.hpp"
#include "plugin/clip/clip-cache.hpp"
#include "plugin/clip/clip-decoder.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
}

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

using namespace pm::clip;

static int failures = 0;

static void check(bool ok, const char *expr, int line)
{
	if (!ok) {
		std::printf("clip-media-tests.cpp:%d: CHECK failed: %s\n", line, expr);
		++failures;
	}
}

#define CHECK(cond) check((cond), #cond, __LINE__)

constexpr int kWidth = 128;
constexpr int kHeight = 72;
constexpr int kFps = 30;
constexpr int kFrames = 90; // 3 s

struct Codec {
	const char *encoder;
	AVPixelFormat format;
	const char *file;
	bool intraOnly;
};

// Writes a clip; false if this FFmpeg has no such encoder.
static bool encode(const Codec &c)
{
	const AVCodec *codec = avcodec_find_encoder_by_name(c.encoder);
	if (!codec) {
		std::printf("  no %s encoder: skipped\n", c.encoder);
		return false;
	}
	AVFormatContext *fmt = nullptr;
	if (avformat_alloc_output_context2(&fmt, nullptr, nullptr, c.file) < 0) {
		return false;
	}
	AVStream *stream = avformat_new_stream(fmt, nullptr);
	AVCodecContext *ctx = avcodec_alloc_context3(codec);
	ctx->width = kWidth;
	ctx->height = kHeight;
	ctx->pix_fmt = c.format;
	ctx->time_base = {1, kFps};
	ctx->framerate = {kFps, 1};
	ctx->gop_size = c.intraOnly ? 1 : kFps;
	ctx->max_b_frames = c.intraOnly ? 0 : 2;
	ctx->bit_rate = 4'000'000;
	if (fmt->oformat->flags & AVFMT_GLOBALHEADER) {
		ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	}
	if (std::string(c.encoder) == "libx264") {
		av_opt_set(ctx->priv_data, "preset", "veryfast", 0);
	}
	if (avcodec_open2(ctx, codec, nullptr) < 0) {
		std::printf("  could not open the %s encoder\n", c.encoder);
		++failures;
		return false;
	}
	avcodec_parameters_from_context(stream->codecpar, ctx);
	stream->time_base = ctx->time_base;
	avio_open(&fmt->pb, c.file, AVIO_FLAG_WRITE);
	if (avformat_write_header(fmt, nullptr) < 0) {
		return false;
	}

	AVFrame *frame = av_frame_alloc();
	frame->format = c.format;
	frame->width = kWidth;
	frame->height = kHeight;
	av_frame_get_buffer(frame, 0);
	AVPacket *packet = av_packet_alloc();
	const bool deep = c.format == AV_PIX_FMT_YUV422P10LE;
	auto drain = [&] {
		while (avcodec_receive_packet(ctx, packet) == 0) {
			// MOV and MP4 drop a last frame that has no duration.
			if (packet->duration == 0) {
				packet->duration = 1;
			}
			av_packet_rescale_ts(packet, ctx->time_base, stream->time_base);
			packet->stream_index = stream->index;
			av_interleaved_write_frame(fmt, packet);
		}
	};
	for (int i = 0; i < kFrames; ++i) {
		av_frame_make_writable(frame);
		const int luma = 16 + 2 * i;
		for (int plane = 0; plane < 3; ++plane) {
			const int value = plane == 0 ? luma : 128;
			const int rows = plane == 0 || (c.format != AV_PIX_FMT_YUVJ420P && c.format != AV_PIX_FMT_YUV420P)
						 ? kHeight
						 : kHeight / 2;
			for (int y = 0; y < rows; ++y) {
				uint8_t *row = frame->data[plane] + (ptrdiff_t)y * frame->linesize[plane];
				if (deep) {
					auto *samples = reinterpret_cast<uint16_t *>(row);
					for (int x = 0; x < frame->linesize[plane] / 2; ++x) {
						samples[x] = (uint16_t)(value * 4);
					}
				} else {
					std::fill(row, row + frame->linesize[plane], (uint8_t)value);
				}
			}
		}
		frame->pts = i;
		avcodec_send_frame(ctx, frame);
		drain();
	}
	avcodec_send_frame(ctx, nullptr);
	drain();
	av_write_trailer(fmt);
	avio_closep(&fmt->pb);
	av_packet_free(&packet);
	av_frame_free(&frame);
	avcodec_free_context(&ctx);
	avformat_free_context(fmt);
	return true;
}

// The frame index a decoded frame shows: from its mean luma.
static int indexOf(const DecodedFrame &f)
{
	const AVFrame *a = f.frame;
	const bool deep = a->format == AV_PIX_FMT_YUV422P10LE;
	double sum = 0.0;
	for (int y = 0; y < a->height; ++y) {
		const uint8_t *row = a->data[0] + (ptrdiff_t)y * a->linesize[0];
		for (int x = 0; x < a->width; ++x) {
			sum += deep ? reinterpret_cast<const uint16_t *>(row)[x] / 4.0 : row[x];
		}
	}
	const double mean = sum / (a->width * a->height);
	return (int)std::lround((mean - 16.0) / 2.0);
}

static void testDecoder(const Codec &c)
{
	Decoder d;
	std::string error;
	CHECK(d.open(c.file, error));
	CHECK(std::abs(d.info().frameRate - kFps) < 1e-6);
	CHECK(std::abs(d.info().duration - 3.0) < 0.05);
	CHECK(d.info().intraOnly == c.intraOnly);

	int expected = 0;
	while (FramePtr f = d.next()) {
		CHECK(indexOf(*f) == expected);
		CHECK(frameAt(f->time, kFps) == expected);
		++expected;
	}
	CHECK(expected == kFrames);
	CHECK(d.eof());

	// Random access: back to the middle (long-GOP: from the keyframe).
	for (int target : {45, 3, 89, 31}) {
		const double t = (target + 0.5) / kFps;
		CHECK(d.seek(t));
		FramePtr f = d.next(t);
		CHECK(f && indexOf(*f) == target);
	}
	// What OBS gets.
	d.seek(0.0);
	FramePtr f = d.next();
	const obs_source_frame out = f->toObs();
	CHECK(out.width == kWidth && out.height == kHeight);
	CHECK(out.format != VIDEO_FORMAT_NONE);
	CHECK(out.data[0] == f->frame->data[0]);
}

// Waits until the cache has the frame for `time`, up to `timeoutMs`.
static FramePtr waitFor(const FrameCache &cache, double time, int timeoutMs)
{
	for (int waited = 0; waited <= timeoutMs; waited += 2) {
		FramePtr f = cache.frameAt(time);
		if (f && f->covers(time)) {
			return f;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return cache.frameAt(time);
}

// Beat lock through the cache: the frame shown for a beat is the one the
// playhead asks for.
static void testBeatLock(const Codec &c, size_t limitBytes, bool expectWhole)
{
	Settings s;
	s.bpm = 60.0;
	s.multiplier = 2.0; // 120: 3 s = 6 beats
	s.downbeat = 1.0;   // frame 30
	FrameCache cache;
	FrameCache::Config config;
	config.path = c.file;
	config.downbeat = s.downbeat;
	config.limitBytes = limitBytes;
	cache.open(config);
	for (int i = 0; i < 500 && cache.status().phase == FrameCache::Phase::Opening; ++i) {
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	const FrameCache::Status status = cache.status();
	CHECK(status.phase == FrameCache::Phase::Ready);
	CHECK(status.whole == expectWhole);
	CHECK(status.loopFrames == (size_t)kFrames);

	Playhead p;
	p.configure(s, status.info.duration);
	p.launch(13.0, pm::tempo::nextBoundary(13.0, 4.0)); // on beat 16
	// Play 24 beats (four loops) at 120 BPM and 60 frames a second.
	int exact = 0, steps = 0, waited = 0;
	for (double beat = 15.0; beat < 40.0; beat += 2.0 / 60.0, ++steps) {
		pm::tempo::Snapshot now;
		now.beat = beat;
		now.bpm = 120.0;
		const double time = p.update(now, 1.0 / 60.0);
		cache.setPlayhead(time, p.speed());
		const int64_t want = beat < 16.0 ? 30 : frameAt(time, kFps);
		FramePtr f = cache.frameAt(time);
		if (f && f->covers(time)) {
			++exact;
		} else {
			++waited;
			f = waitFor(cache, time, 2000);
		}
		CHECK(f && indexOf(*f) == want);
		if (std::abs(beat - std::round(beat)) < 1e-6 && (int)std::round(beat) % 4 == 0) {
			std::printf("  %s beat %5.2f -> %.4f s -> frame %lld (decoded frame %d)\n", c.encoder, beat,
				    time, (long long)want, f ? indexOf(*f) : -1);
		}
	}
	std::printf("  %s %s: %d of %d frames ready at once (not paced: decoding races the test), %d waited for\n", c.encoder,
		    expectWhole ? "whole loop" : "streaming", exact, steps, waited);
	if (expectWhole) {
		CHECK(cache.status().frames == (size_t)kFrames);
	}
	cache.close();
}

static void testAnalyzer(const Codec &c)
{
	std::atomic<bool> cancel{false};
	FileAnalysis a;
	std::string error;
	CHECK(analyzeFile(c.file, cancel, a, error));
	CHECK(a.frames == (size_t)kFrames);
	CHECK(std::abs(a.sampleRate - kFps) < 1e-6);
	// A ramp: no seamless loop inside, so the whole clip.
	CHECK(std::abs(a.result.loopEnd - 3.0) < 0.05);
}

// clip-media-tests <file>...: prints the analysis of each file instead.
static int analyzeFiles(int argc, char **argv)
{
	for (int i = 1; i < argc; ++i) {
		std::atomic<bool> cancel{false};
		FileAnalysis a;
		std::string error;
		if (!analyzeFile(argv[i], cancel, a, error)) {
			std::printf("%s: %s\n", argv[i], error.c_str());
			continue;
		}
		const Analysis &r = a.result;
		std::printf("%s: %zu frames at %.3f/s: %.3f BPM x %g (confidence %.2f), loop %.3f-%.3f s (seam %.2f), "
			    "downbeat %.3f s\n",
			    argv[i], a.frames, a.sampleRate, r.bpm, r.multiplier, r.confidence, r.loopStart, r.loopEnd,
			    r.loopCost, r.downbeat);
	}
	return 0;
}

int main(int argc, char **argv)
{
	if (argc > 1) {
		return analyzeFiles(argc, argv);
	}

	const Codec codecs[] = {
		{"mjpeg", AV_PIX_FMT_YUVJ420P, "clip-test-mjpeg.mov", true},
		{"prores_ks", AV_PIX_FMT_YUV422P10LE, "clip-test-prores.mov", true},
		{"libx264", AV_PIX_FMT_YUV420P, "clip-test-h264.mp4", false},
	};
	for (const Codec &c : codecs) {
		std::printf("%s:\n", c.encoder);
		if (!encode(c)) {
			continue;
		}
		testDecoder(c);
		testBeatLock(c, size_t(1024) << 20, true);
		// Too big for its limit: streams.
		testBeatLock(c, size_t(64) << 10, false);
		testAnalyzer(c);
		std::remove(c.file);
	}
	FrameCache::waitForWorkers(2000);
	CHECK(FrameCache::budgetUsed() == 0);
	if (failures) {
		std::printf("%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("clip-media-tests: all passed\n");
	return 0;
}
