// hap-convert <kind> <file or folder>...: converts clips to HAP the way the
// Clip source's "Convert for VJ" does. kind: hap, hap_alpha or hap_q.
// Needs the FFmpeg DLLs OBS ships on PATH.

#include "plugin/clip/clip-convert.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace pm::clip;

// hap-convert --synth out.mov [seconds] [width] [height]: an MJPEG test clip
// (moving colour bars with a beat flash every 0.5 s at 30 fps) to convert.
static int synth(int argc, char **argv)
{
	const char *file = argv[2];
	const int seconds = argc > 3 ? std::atoi(argv[3]) : 8;
	const int width = argc > 4 ? std::atoi(argv[4]) : 1280;
	const int height = argc > 5 ? std::atoi(argv[5]) : 720;
	const bool alpha = argc > 6 && std::string(argv[6]) == "alpha";
	const AVCodec *codec = avcodec_find_encoder_by_name(alpha ? "png" : "mjpeg");
	AVFormatContext *fmt = nullptr;
	if (!codec || avformat_alloc_output_context2(&fmt, nullptr, nullptr, file) < 0) {
		return 1;
	}
	AVStream *stream = avformat_new_stream(fmt, nullptr);
	AVCodecContext *ctx = avcodec_alloc_context3(codec);
	ctx->width = width;
	ctx->height = height;
	ctx->pix_fmt = alpha ? AV_PIX_FMT_RGBA : AV_PIX_FMT_YUVJ420P;
	ctx->time_base = {1, 30};
	ctx->framerate = {30, 1};
	if (!alpha) {
		ctx->flags |= AV_CODEC_FLAG_QSCALE;
		ctx->global_quality = FF_QP2LAMBDA * 3;
	}
	if (fmt->oformat->flags & AVFMT_GLOBALHEADER) {
		ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	}
	if (avcodec_open2(ctx, codec, nullptr) < 0) {
		return 1;
	}
	avcodec_parameters_from_context(stream->codecpar, ctx);
	stream->time_base = ctx->time_base;
	if (avio_open(&fmt->pb, file, AVIO_FLAG_WRITE) < 0) {
		return 1;
	}
	if (avformat_write_header(fmt, nullptr) < 0) {
		return 1;
	}
	std::vector<uint8_t> rgb((size_t)width * height * (alpha ? 4 : 3));
	AVFrame *frame = av_frame_alloc();
	frame->format = ctx->pix_fmt;
	frame->width = width;
	frame->height = height;
	av_frame_get_buffer(frame, 0);
	AVPacket *packet = av_packet_alloc();
	SwsContext *sws = sws_getContext(width, height, alpha ? AV_PIX_FMT_RGBA : AV_PIX_FMT_RGB24, width, height, ctx->pix_fmt, SWS_BILINEAR, nullptr,
					 nullptr, nullptr);
	auto drain = [&] {
		while (avcodec_receive_packet(ctx, packet) == 0) {
			av_packet_rescale_ts(packet, ctx->time_base, stream->time_base);
			packet->stream_index = stream->index;
			av_interleaved_write_frame(fmt, packet);
		}
	};
	for (int i = 0; i < seconds * 30; ++i) {
		const double flash = std::max(0.0, 1.0 - std::fmod(i / 30.0, 0.5) * 6.0);
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				if (alpha) {
					// A red disc whose edge fades out (straight alpha, pure red under it).
					const double dx = x - width / 2.0, dy = y - height / 2.0;
					const double d = std::sqrt(dx * dx + dy * dy) / (height * 0.4);
					uint8_t *q = &rgb[((size_t)y * width + x) * 4];
					q[0] = 255, q[1] = 0, q[2] = 0;
					q[3] = (uint8_t)(255.0 * std::clamp((1.0 - d) / 0.3, 0.0, 1.0));
					continue;
				}
				uint8_t *p = &rgb[((size_t)y * width + x) * 3];
				const double u = (double)x / width + i / 120.0;
				const double bar = std::floor(std::fmod(u, 1.0) * 8.0);
				p[0] = (uint8_t)std::min(255.0, 40.0 + 30.0 * bar + 120.0 * flash);
				p[1] = (uint8_t)(255.0 * y / height);
				p[2] = (uint8_t)(255.0 - 30.0 * bar);
			}
		}
		const uint8_t *src[1] = {rgb.data()};
		const int stride[1] = {width * (alpha ? 4 : 3)};
		av_frame_make_writable(frame);
		sws_scale(sws, src, stride, 0, height, frame->data, frame->linesize);
		frame->pts = i;
		avcodec_send_frame(ctx, frame);
		drain();
	}
	avcodec_send_frame(ctx, nullptr);
	drain();
	av_write_trailer(fmt);
	avio_closep(&fmt->pb);
	return 0;
}

static std::vector<std::string> utf8Args(int argc, char **argv)
{
	std::vector<std::string> args(argv, argv + argc);
#ifdef _WIN32
	// The narrow argv is in the ANSI code page; the converter takes UTF-8.
	int count = 0;
	if (wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &count)) {
		args.clear();
		for (int i = 0; i < count; ++i) {
			const int n = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
			std::string s((size_t)std::max(0, n - 1), '\0');
			WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, s.data(), n, nullptr, nullptr);
			args.push_back(s);
		}
		LocalFree(wide);
	}
#endif
	return args;
}

static bool isDirectory(const std::string &utf8)
{
	std::error_code ec;
	return std::filesystem::is_directory(
		std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(utf8.data()), utf8.size())), ec);
}

int main(int argc, char **argv)
{
	const std::vector<std::string> args = utf8Args(argc, argv);
	argc = (int)args.size();
	if (argc >= 3 && args[1] == "--synth") {
		std::vector<char *> utf8Argv;
		for (const std::string &a : args) {
			utf8Argv.push_back(const_cast<char *>(a.c_str()));
		}
		return synth(argc, utf8Argv.data());
	}
	if (argc < 3) {
		std::printf("usage: hap-convert hap|hap_alpha|hap_q <file or folder>...\n");
		return 2;
	}
	ConvertOptions options;
	options.kind = hapKindFromKey(args[1], HapKind::Hap);
	int failed = 0;
	auto show = [&](const ConvertResult &r) {
		if (r.ok) {
			std::printf("%s -> %s%s (%zu frames, %llu -> %llu bytes)\n", r.input.c_str(), r.output.c_str(),
				    r.skipped ? " [skipped]" : "", r.frames, r.inputBytes, r.outputBytes);
		} else {
			std::printf("%s: FAILED: %s\n", r.input.c_str(), r.error.c_str());
			++failed;
		}
	};
	for (int i = 2; i < argc; ++i) {
		if (isDirectory(args[(size_t)i])) {
			for (const ConvertResult &r : convertFolder(args[(size_t)i], true, options)) {
				show(r);
			}
		} else {
			show(convertToHap(args[(size_t)i], options, [](double f) {
				std::printf("\r%3.0f%%", f * 100.0);
				return true;
			}));
		}
	}
	return failed ? 1 : 0;
}
