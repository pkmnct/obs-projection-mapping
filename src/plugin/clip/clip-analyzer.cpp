#include "plugin/clip/clip-analyzer.hpp"

#include "plugin/clip/clip-decoder.hpp"

extern "C" {
#include <libavutil/frame.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <vector>

namespace pm::clip {

namespace {

// Frames are analysed this small (width; height keeps the aspect), at up
// to this many a second: enough for flashes and cuts at DJ tempos.
constexpr int kAnalysisWidth = 96;
constexpr double kMaxSampleRate = 30.0;

// swscale wants the full-range YUV formats as their plain ones with the
// range set separately.
AVPixelFormat plainFormat(int format, bool &fullRange)
{
	switch (format) {
	case AV_PIX_FMT_YUVJ420P:
		fullRange = true;
		return AV_PIX_FMT_YUV420P;
	case AV_PIX_FMT_YUVJ422P:
		fullRange = true;
		return AV_PIX_FMT_YUV422P;
	case AV_PIX_FMT_YUVJ444P:
		fullRange = true;
		return AV_PIX_FMT_YUV444P;
	default:
		return (AVPixelFormat)format;
	}
}

} // namespace

bool analyzeFile(const std::string &path, const std::atomic<bool> &cancel, FileAnalysis &out, std::string &error)
{
	Decoder decoder;
	if (!decoder.open(path, error, false) /* needs decoded pictures */) {
		return false;
	}
	const MediaInfo &info = decoder.info();
	// Every k-th frame, so samples stay evenly spaced.
	const int every = std::max(1, (int)std::ceil(info.frameRate / kMaxSampleRate - 1e-6));
	const double rate = info.frameRate / every;
	const int width = kAnalysisWidth;
	const int height = std::max(
		1, info.width > 0 ? (int)std::lround((double)kAnalysisWidth * info.height / info.width) : kAnalysisWidth);

	std::vector<uint8_t> rgb((size_t)width * height * 3);
	uint8_t *dst[4] = {rgb.data(), nullptr, nullptr, nullptr};
	int dstStride[4] = {width * 3, 0, 0, 0};
	SwsContext *sws = nullptr;
	std::vector<Features> frames;
	int index = 0;
	while (!cancel) {
		FramePtr frame = decoder.next();
		if (!frame || frame->time > kAnalysisSeconds) {
			break;
		}
		if (index++ % every != 0) {
			continue;
		}
		const AVFrame *f = frame->frame;
		bool fullRange = f->color_range == AVCOL_RANGE_JPEG;
		const AVPixelFormat format = plainFormat(f->format, fullRange);
		SwsContext *next = sws_getCachedContext(sws, f->width, f->height, format, width, height,
							AV_PIX_FMT_RGB24, SWS_AREA, nullptr, nullptr, nullptr);
		if (!next) {
			// sws_getCachedContext freed the old context.
			error = "could not scale the frames";
			return false;
		}
		if (next != sws) {
			sws = next;
			const int *coefficients = sws_getCoefficients(SWS_CS_DEFAULT);
			sws_setColorspaceDetails(sws, coefficients, fullRange ? 1 : 0, coefficients, 1, 0, 1 << 16,
						 1 << 16);
		}
		sws_scale(sws, f->data, f->linesize, 0, f->height, dst, dstStride);
		frames.push_back(frameFeatures(rgb.data(), width, height, width * 3));
	}
	sws_freeContext(sws);
	if (cancel) {
		error = "cancelled";
		return false;
	}
	if (frames.size() < 8) {
		error = "too short to analyse";
		return false;
	}
	out.result = analyze(frames, rate);
	out.duration = info.duration;
	out.sampleRate = rate;
	out.frames = frames.size();
	return true;
}

} // namespace pm::clip
