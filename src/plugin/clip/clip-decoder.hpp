#pragma once

// FFmpeg decoding for the Clip source: opens a file's first video stream,
// seeks, and decodes frames into pixel formats OBS shows directly
// (converting the rest with swscale). Uses the FFmpeg libraries OBS ships.
//
// Media time 0 is the first frame. A decoder is used by one thread at a
// time; the frames it returns are immutable and may be shared.

#include "core/hap.hpp"

#include <obs.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct AVCodecContext;
struct AVFormatContext;
struct AVFrame;
struct AVPacket;
struct SwsContext;

namespace pm::clip {

struct DecodedFrame {
	DecodedFrame(AVFrame *frame, double time, double duration);
	// A HAP frame: the GPU texture's blocks, still compressed, for upload as
	// they are. `width` and `height` are the picture's; the blocks cover them
	// rounded up to 4.
	DecodedFrame(std::vector<uint8_t> blocks, pm::hap::Format format, uint32_t width, uint32_t height, double time,
		     double duration);
	~DecodedFrame();
	DecodedFrame(const DecodedFrame &) = delete;
	DecodedFrame &operator=(const DecodedFrame &) = delete;

	AVFrame *frame; // owned; its pixel format maps to an OBS video format (null for a texture)
	std::vector<uint8_t> blocks; // a HAP texture's DXT blocks (then `frame` is null)
	pm::hap::Format hapFormat = pm::hap::Format::Dxt1;
	uint32_t width = 0, height = 0; // of the picture, for a texture
	double time;     // media seconds
	double duration;
	size_t bytes;    // memory the frame holds

	bool isTexture() const { return !blocks.empty(); }
	double end() const { return time + duration; }
	bool covers(double t) const { return t >= time - 1e-6 && t < end() - 1e-6; }

	// The frame as OBS takes it (pointing into `frame`; obs_source_output_video
	// copies it). Not for a texture.
	obs_source_frame toObs() const;
};

using FramePtr = std::shared_ptr<const DecodedFrame>;

struct MediaInfo {
	double duration = 0.0;  // seconds
	double frameRate = 0.0; // frames per second (30 if the file does not say)
	int width = 0;
	int height = 0;
	bool intraOnly = false; // every frame decodes on its own (HAP, ProRes, DNxHR, MJPEG)
	// HAP kept compressed: frames come as DXT textures for the GPU, not
	// decoded pictures.
	bool compressed = false;
	pm::hap::Format hapFormat = pm::hap::Format::Dxt1;
	std::string codec;
	std::string pixelFormat;
};

class Decoder {
public:
	Decoder();
	~Decoder();
	Decoder(const Decoder &) = delete;
	Decoder &operator=(const Decoder &) = delete;

	// `allowCompressed`: HAP is demuxed only, its frames left compressed
	// for the GPU; false decodes it with FFmpeg like any other codec.
	bool open(const std::string &path, std::string &error, bool allowCompressed = true);
	const MediaInfo &info() const { return info_; }

	// Continues from the keyframe at or before `time`.
	bool seek(double time);

	// The next frame that is still showing at `skipBefore` or later; earlier
	// ones are dropped (intra-only: without decoding them). Null at the end
	// of the media or on an error.
	FramePtr next(double skipBefore = -1.0);

	bool eof() const { return eof_; }
	// The end of the last frame returned, or the seek target.
	double position() const { return position_; }

private:
	FramePtr nextTexture(double skipBefore);
	FramePtr convert(AVFrame *frame, double time, double duration);
	void close();

	AVFormatContext *format_ = nullptr;
	AVCodecContext *codec_ = nullptr;
	AVPacket *packet_ = nullptr;
	AVFrame *frame_ = nullptr;
	SwsContext *sws_ = nullptr;
	int stream_ = -1;
	int64_t startPts_ = 0;
	double timeBase_ = 0.0;
	MediaInfo info_;
	bool compressed_ = false;
	bool draining_ = false;
	bool eof_ = false;
	double position_ = 0.0;
};

} // namespace pm::clip
