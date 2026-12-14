// hap-convert <kind> <file or folder>...: converts clips to HAP the way the
// Clip source's "Convert for VJ" does. kind: hap, hap_alpha or hap_q.
// Needs the FFmpeg DLLs OBS ships on PATH.

#include "plugin/clip/clip-convert.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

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
	const AVCodec *codec = avcodec_find_encoder_by_name("mjpeg");
	AVFormatContext *fmt = nullptr;
	if (!codec || avformat_alloc_output_context2(&fmt, nullptr, nullptr, file) < 0) {
		return 1;
	}
	AVStream *stream = avformat_new_stream(fmt, nullptr);
	AVCodecContext *ctx = avcodec_alloc_context3(codec);
	ctx->width = width;
	ctx->height = height;
	ctx->pix_fmt = AV_PIX_FMT_YUVJ420P;
	ctx->time_base = {1, 30};
	ctx->framerate = {30, 1};
	ctx->flags |= AV_CODEC_FLAG_QSCALE;
	ctx->global_quality = FF_QP2LAMBDA * 3;
	if (fmt->oformat->flags & AVFMT_GLOBALHEADER) {
		ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	}
	if (avcodec_open2(ctx, codec, nullptr) < 0) {
		return 1;
	}
	avcodec_parameters_from_context(stream->codecpar, ctx);
	stream->time_base = ctx->time_base;
	avio_open(&fmt->pb, file, AVIO_FLAG_WRITE);
	avformat_write_header(fmt, nullptr);
	std::vector<uint8_t> rgb((size_t)width * height * 3);
	AVFrame *frame = av_frame_alloc();
	frame->format = ctx->pix_fmt;
	frame->width = width;
	frame->height = height;
	av_frame_get_buffer(frame, 0);
	AVPacket *packet = av_packet_alloc();
	SwsContext *sws = sws_getContext(width, height, AV_PIX_FMT_RGB24, width, height, ctx->pix_fmt, SWS_BILINEAR, nullptr,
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
				uint8_t *p = &rgb[((size_t)y * width + x) * 3];
				const double u = (double)x / width + i / 120.0;
				const double bar = std::floor(std::fmod(u, 1.0) * 8.0);
				p[0] = (uint8_t)std::min(255.0, 40.0 + 30.0 * bar + 120.0 * flash);
				p[1] = (uint8_t)(255.0 * y / height);
				p[2] = (uint8_t)(255.0 - 30.0 * bar);
			}
		}
		const uint8_t *src[1] = {rgb.data()};
		const int stride[1] = {width * 3};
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

int main(int argc, char **argv)
{
	if (argc >= 3 && std::string(argv[1]) == "--synth") {
		return synth(argc, argv);
	}
	if (argc < 3) {
		std::printf("usage: hap-convert hap|hap_alpha|hap_q <file or folder>...\n");
		return 2;
	}
	ConvertOptions options;
	options.kind = hapKindFromKey(argv[1], HapKind::Hap);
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
		if (std::filesystem::is_directory(argv[i])) {
			for (const ConvertResult &r : convertFolder(argv[i], true, options)) {
				show(r);
			}
		} else {
			show(convertToHap(argv[i], options, [](double f) {
				std::printf("\r%3.0f%%", f * 100.0);
				return true;
			}));
		}
	}
	return failed ? 1 : 0;
}
