#include "plugin/clip/clip-convert.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <obs.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <pthread/qos.h>
#endif

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <set>
#include <thread>

namespace fs = std::filesystem;

namespace pm::clip {

namespace {

constexpr const char *kSidecarSuffix = ".vj.json";

const std::set<std::string> kVideoExtensions = {".mov", ".mp4", ".m4v", ".mkv", ".webm",
						".avi", ".mxf", ".mpg", ".mpeg", ".ts"};

// A conversion should not starve OBS: it runs at background priority on
// half the cores.
void lowerThreadPriority()
{
#ifdef _WIN32
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#elif defined(__APPLE__)
	pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
}

// Lowers the calling thread's priority for its lifetime.
struct PriorityGuard {
#ifdef _WIN32
	int previous = GetThreadPriority(GetCurrentThread());
	PriorityGuard() { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); }
	~PriorityGuard() { SetThreadPriority(GetCurrentThread(), previous); }
#elif defined(__APPLE__)
	qos_class_t previous = QOS_CLASS_DEFAULT;
	PriorityGuard()
	{
		int rel = 0;
		pthread_get_qos_class_np(pthread_self(), &previous, &rel);
		pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
	}
	~PriorityGuard() { pthread_set_qos_class_self_np(previous, 0); }
#endif
};

int workerThreads()
{
	return (int)std::max(1u, std::thread::hardware_concurrency() / 2);
}

fs::path toPath(const std::string &utf8)
{
	return fs::path(std::u8string(reinterpret_cast<const char8_t *>(utf8.data()), utf8.size()));
}

std::string fromPath(const fs::path &p)
{
	const std::u8string s = p.u8string();
	return std::string(reinterpret_cast<const char *>(s.data()), s.size());
}

bool exists(const std::string &path)
{
	std::error_code ec;
	return fs::exists(toPath(path), ec);
}

std::string errorText(int code)
{
	char text[AV_ERROR_MAX_STRING_SIZE] = {};
	av_strerror(code, text, sizeof(text));
	return text;
}

std::string lower(std::string s)
{
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return s;
}

const char *kindSuffix(HapKind kind)
{
	switch (kind) {
	case HapKind::Hap:
		return ".hap";
	case HapKind::HapAlpha:
		return ".hapa";
	case HapKind::HapQ:
		return ".hapq";
	}
	return ".hap";
}

uint32_t kindTag(HapKind kind)
{
	switch (kind) {
	case HapKind::Hap:
		return MKTAG('H', 'a', 'p', '1');
	case HapKind::HapAlpha:
		return MKTAG('H', 'a', 'p', '5');
	case HapKind::HapQ:
		return MKTAG('H', 'a', 'p', 'Y');
	}
	return MKTAG('H', 'a', 'p', '1');
}

// Frees FFmpeg objects whichever way a function returns.
struct Closer {
	AVFormatContext *in = nullptr;
	AVFormatContext *out = nullptr;
	AVCodecContext *decoder = nullptr;
	AVFrame *frame = nullptr;
	AVFrame *rgba = nullptr;
	AVPacket *packet = nullptr;
	SwsContext *sws = nullptr;
	std::string partial; // the unfinished output, removed unless cleared
	~Closer()
	{
		sws_free_context(&sws);
		av_packet_free(&packet);
		av_frame_free(&rgba);
		av_frame_free(&frame);
		avcodec_free_context(&decoder);
		avformat_close_input(&in);
		if (out) {
			if (out->pb) {
				avio_closep(&out->pb);
			}
			avformat_free_context(out);
		}
		if (!partial.empty()) {
			std::error_code ec;
			fs::remove(toPath(partial), ec);
		}
	}
};

AVColorSpace guessColorspace(const AVFrame *f)
{
	if (f->colorspace != AVCOL_SPC_UNSPECIFIED && f->colorspace != AVCOL_SPC_RESERVED) {
		return f->colorspace;
	}
	return f->height >= 720 ? AVCOL_SPC_BT709 : AVCOL_SPC_BT470BG;
}

} // namespace

const char *hapKindLabel(HapKind kind)
{
	return pm::hap::formatLabel(hapKindFormat(kind));
}

const char *hapKindKey(HapKind kind)
{
	switch (kind) {
	case HapKind::Hap:
		return "hap";
	case HapKind::HapAlpha:
		return "hap_alpha";
	case HapKind::HapQ:
		return "hap_q";
	}
	return "hap";
}

HapKind hapKindFromKey(const std::string &key, HapKind fallback)
{
	for (int i = 0; i < kHapKindCount; ++i) {
		if (key == hapKindKey((HapKind)i)) {
			return (HapKind)i;
		}
	}
	return fallback;
}

pm::hap::Format hapKindFormat(HapKind kind)
{
	switch (kind) {
	case HapKind::Hap:
		return pm::hap::Format::Dxt1;
	case HapKind::HapAlpha:
		return pm::hap::Format::Dxt5;
	case HapKind::HapQ:
		return pm::hap::Format::YCoCg5;
	}
	return pm::hap::Format::Dxt1;
}

// --- Sidecars ------------------------------------------------------------------

std::string sidecarPathFor(const std::string &path)
{
	const size_t slash = path.find_last_of("/\\");
	const size_t dot = path.find_last_of('.');
	if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
		return path + kSidecarSuffix;
	}
	return path.substr(0, dot) + kSidecarSuffix;
}

std::string sidecarFor(const std::string &path)
{
	if (path.empty()) {
		return {};
	}
	for (const std::string &candidate : {path + kSidecarSuffix, sidecarPathFor(path)}) {
		if (exists(candidate)) {
			return candidate;
		}
	}
	return {};
}

// --- Conversion ----------------------------------------------------------------

// The source file name a converted clip records, or empty.
static std::string sourceOf(const std::string &converted)
{
	AVFormatContext *ctx = nullptr;
	std::string out;
	if (avformat_open_input(&ctx, converted.c_str(), nullptr, nullptr) >= 0) {
		if (const AVDictionaryEntry *e = av_dict_get(ctx->metadata, "comment", nullptr, 0)) {
			out = e->value;
		}
		avformat_close_input(&ctx);
	}
	return out;
}

std::string convertedPath(const std::string &input, HapKind kind, const std::string &outputDir)
{
	const fs::path in = toPath(input);
	const fs::path dir = outputDir.empty() ? in.parent_path() : toPath(outputDir);
	// "a.mov" and "a.mp4" side by side would both become "a.hap.mov": then
	// each keeps its extension in the name ("a.mov.hap.mov").
	std::u8string base = in.stem().u8string();
	std::error_code ec;
	for (const std::string &ext : kVideoExtensions) {
		const fs::path other = in.parent_path() / (in.stem().u8string() + std::u8string(reinterpret_cast<const char8_t *>(ext.c_str())));
		if (lower(ext) != lower(fromPath(in.extension())) && fs::exists(other, ec)) {
			base = in.filename().u8string();
			break;
		}
	}
	return fromPath(dir / (base + std::u8string(reinterpret_cast<const char8_t *>(kindSuffix(kind))) + u8".mov"));
}

ConvertResult convertToHap(const std::string &input, const ConvertOptions &options, const ProgressFn &progress)
{
	ConvertResult result;
	result.input = input;
	result.output = convertedPath(input, options.kind, options.outputDir);
	PriorityGuard priority; // restored when this call returns
	// A converted file remembers its source, so it keeps its name when a
	// same-stem sibling shows up later.
	{
		const fs::path in = toPath(input);
		const fs::path plain = (options.outputDir.empty() ? in.parent_path() : toPath(options.outputDir)) /
				       (in.stem().u8string() + std::u8string(reinterpret_cast<const char8_t *>(kindSuffix(options.kind))) + u8".mov");
		std::error_code pec;
		if (fromPath(plain) != result.output && fs::exists(plain, pec) &&
		    sourceOf(fromPath(plain)) == fromPath(in.filename())) {
			result.output = fromPath(plain);
		}
	}
	auto fail = [&](const std::string &error) {
		result.error = error;
		return result;
	};

	if (toPath(input) == toPath(result.output)) {
		return fail("the output would replace the original");
	}
	std::error_code ec;
	result.inputBytes = (unsigned long long)fs::file_size(toPath(input), ec);
	if (!options.overwrite && exists(result.output)) {
		result.ok = result.skipped = true;
		return result;
	}

	Closer c;
	int ret = avformat_open_input(&c.in, input.c_str(), nullptr, nullptr);
	if (ret < 0) {
		return fail("could not open the file (" + errorText(ret) + ")");
	}
	if (avformat_find_stream_info(c.in, nullptr) < 0) {
		return fail("could not read the file");
	}
	const int streamIndex = av_find_best_stream(c.in, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
	if (streamIndex < 0) {
		return fail("the file has no video");
	}
	AVStream *inStream = c.in->streams[streamIndex];
	const AVCodecParameters *par = inStream->codecpar;
	if (par->codec_id == AV_CODEC_ID_HAP) {
		result.ok = result.skipped = true; // already HAP
		result.output = input;
		return result;
	}
	const AVCodec *codec = avcodec_find_decoder(par->codec_id);
	if (!codec) {
		return fail(std::string("no decoder for ") + avcodec_get_name(par->codec_id));
	}
	c.decoder = avcodec_alloc_context3(codec);
	if (!c.decoder || avcodec_parameters_to_context(c.decoder, par) < 0) {
		return fail("could not set up the decoder");
	}
	c.decoder->thread_count = workerThreads();
	c.decoder->pkt_timebase = inStream->time_base;
	ret = avcodec_open2(c.decoder, codec, nullptr);
	if (ret < 0) {
		return fail("could not open the decoder (" + errorText(ret) + ")");
	}
	for (unsigned i = 0; i < c.in->nb_streams; ++i) {
		if ((int)i != streamIndex) {
			c.in->streams[i]->discard = AVDISCARD_ALL;
		}
	}
	c.packet = av_packet_alloc();
	c.frame = av_frame_alloc();
	c.rgba = av_frame_alloc();
	c.sws = sws_alloc_context();
	if (!c.packet || !c.frame || !c.rgba || !c.sws) {
		return fail("out of memory");
	}

	// Constant frame rate clips get a time base of one frame, so every
	// frame lasts exactly one tick; others keep the original's.
	const AVRational rate = av_guess_frame_rate(c.in, inStream, nullptr);
	const bool constant = rate.num > 0 && rate.den > 0 && inStream->r_frame_rate.num > 0 &&
			      av_cmp_q(inStream->r_frame_rate, inStream->avg_frame_rate) == 0;
	const AVRational outBase = constant ? av_inv_q(rate) : inStream->time_base;
	const int64_t startPts = inStream->start_time != AV_NOPTS_VALUE ? inStream->start_time : 0;
	double duration = 0.0;
	if (inStream->duration != AV_NOPTS_VALUE && inStream->duration > 0) {
		duration = (double)inStream->duration * av_q2d(inStream->time_base);
	} else if (c.in->duration > 0) {
		duration = (double)c.in->duration / AV_TIME_BASE;
	}

	const std::string partial = result.output + ".partial";
	c.partial = partial; // removed on any failure below
	{
		std::error_code mk;
		fs::create_directories(toPath(result.output).parent_path(), mk);
	}
	ret = avformat_alloc_output_context2(&c.out, nullptr, "mov", partial.c_str());
	if (ret < 0 || !c.out) {
		return fail("this FFmpeg cannot write QuickTime files");
	}
	AVStream *outStream = avformat_new_stream(c.out, nullptr);
	if (!outStream) {
		return fail("out of memory");
	}
	outStream->time_base = outBase;
	outStream->avg_frame_rate = rate;
	AVCodecParameters *op = outStream->codecpar;
	op->codec_type = AVMEDIA_TYPE_VIDEO;
	op->codec_id = AV_CODEC_ID_HAP;
	op->codec_tag = kindTag(options.kind);
	op->width = par->width;
	op->height = par->height;
	op->format = AV_PIX_FMT_RGBA;
	op->bits_per_coded_sample = options.kind == HapKind::Hap ? 24 : 32;
	ret = avio_open(&c.out->pb, partial.c_str(), AVIO_FLAG_WRITE);
	if (ret < 0) {
		return fail("could not write " + partial + " (" + errorText(ret) + ")");
	}
	av_dict_set(&c.out->metadata, "comment", fromPath(toPath(input).filename()).c_str(), 0);
	ret = avformat_write_header(c.out, nullptr);
	if (ret < 0) {
		return fail("could not start the output (" + errorText(ret) + ")");
	}

	const pm::hap::Format format = hapKindFormat(options.kind);
	AVPacket *pending = av_packet_alloc();
	bool havePending = false;
	int64_t lastPts = -1;
	bool cancelled = false;

	auto writePending = [&](int64_t duration_ticks) {
		pending->duration = std::max<int64_t>(1, duration_ticks);
		pending->stream_index = outStream->index;
		pending->flags |= AV_PKT_FLAG_KEY;
		// The muxer picks its own time base (a MOV's timescale).
		av_packet_rescale_ts(pending, outBase, outStream->time_base);
		int r = av_interleaved_write_frame(c.out, pending);
		av_packet_unref(pending);
		havePending = false;
		return r;
	};
	auto encode = [&](AVFrame *in) -> std::string {
		in->colorspace = guessColorspace(in);
		if (!c.rgba->data[0] || c.rgba->width != in->width || c.rgba->height != in->height) {
			av_frame_unref(c.rgba);
			c.rgba->format = AV_PIX_FMT_RGBA;
			c.rgba->width = in->width;
			c.rgba->height = in->height;
			if (av_frame_get_buffer(c.rgba, 0) < 0) {
				return "out of memory";
			}
		}
		const int r = sws_scale_frame(c.sws, c.rgba, in);
		if (r < 0) {
			return "could not convert a frame (" + errorText(r) + ")";
		}
		const std::vector<uint8_t> texture = pm::hap::compressTexture(
			format, c.rgba->data[0], (uint32_t)in->width, (uint32_t)in->height, (size_t)c.rgba->linesize[0],
			workerThreads(), lowerThreadPriority);
		const std::vector<uint8_t> data =
			pm::hap::packFrame(format, texture.data(), texture.size(), true, options.chunks);
		int64_t pts;
		const int64_t bestPts = in->best_effort_timestamp != AV_NOPTS_VALUE ? in->best_effort_timestamp : in->pts;
		if (constant) {
			const double seconds = (double)(bestPts - startPts) * av_q2d(inStream->time_base);
			pts = (int64_t)std::llround(seconds / av_q2d(outBase));
		} else {
			pts = bestPts - startPts;
		}
		pts = std::max<int64_t>(0, pts);
		if (pts <= lastPts) {
			pts = lastPts + 1;
		}
		if (havePending) {
			const int w = writePending(pts - lastPts);
			if (w < 0) {
				return "could not write a frame (" + errorText(w) + ")";
			}
		}
		if (av_new_packet(pending, (int)data.size()) < 0) {
			return "out of memory";
		}
		std::copy(data.begin(), data.end(), pending->data);
		pending->pts = pending->dts = pts;
		havePending = true;
		lastPts = pts;
		++result.frames;
		if (progress && duration > 0.0) {
			const double t = (double)(bestPts - startPts) * av_q2d(inStream->time_base);
			if (!progress(std::clamp(t / duration, 0.0, 1.0))) {
				cancelled = true;
			}
		}
		return {};
	};

	std::string error;
	auto receive = [&]() {
		while (error.empty() && !cancelled) {
			const int r = avcodec_receive_frame(c.decoder, c.frame);
			if (r < 0) {
				break;
			}
			error = encode(c.frame);
			av_frame_unref(c.frame);
		}
	};
	while (error.empty() && !cancelled) {
		ret = av_read_frame(c.in, c.packet);
		if (ret < 0) {
			break;
		}
		if (c.packet->stream_index == streamIndex) {
			avcodec_send_packet(c.decoder, c.packet);
			receive();
		}
		av_packet_unref(c.packet);
	}
	if (error.empty() && !cancelled) {
		avcodec_send_packet(c.decoder, nullptr);
		receive();
	}
	if (error.empty() && !cancelled && havePending) {
		// The last frame lasts as long as the one before.
		const int64_t last = std::max<int64_t>(1, constant ? 1 : (int64_t)std::llround(1.0 / av_q2d(rate) / av_q2d(outBase)));
		const int w = writePending(last);
		if (w < 0) {
			error = "could not write a frame (" + errorText(w) + ")";
		}
	}
	av_packet_free(&pending);
	if (error.empty() && !cancelled && result.frames == 0) {
		error = "no frames decoded";
	}
	if (error.empty() && !cancelled) {
		ret = av_write_trailer(c.out);
		if (ret < 0) {
			error = "could not finish the output (" + errorText(ret) + ")";
		}
	}
	avio_closep(&c.out->pb);

	if (cancelled || !error.empty()) {
		std::error_code rm;
		fs::remove(toPath(partial), rm);
		result.cancelled = cancelled;
		result.error = cancelled ? "cancelled" : error;
		return result;
	}
	std::error_code mv;
	fs::remove(toPath(result.output), mv);
	fs::rename(toPath(partial), toPath(result.output), mv);
	if (mv) {
		return fail("could not write " + result.output + " (" + mv.message() + ")");
	}
	c.partial.clear(); // renamed into place
	result.outputBytes = (unsigned long long)fs::file_size(toPath(result.output), mv);

	// The clip's BPM, loop and downbeat are times in the clip: they hold.
	const std::string sidecar = sidecarFor(input);
	if (!sidecar.empty()) {
		const std::string target = sidecarPathFor(result.output);
		std::error_code cp;
		fs::copy_file(toPath(sidecar), toPath(target), fs::copy_options::overwrite_existing, cp);
		if (!cp) {
			result.sidecar = target;
		}
	}
	result.ok = true;
	return result;
}

// --- Folders -------------------------------------------------------------------

std::vector<std::string> findClips(const std::string &folder, bool recursive)
{
	const std::set<std::string> &extensions = kVideoExtensions;
	std::vector<std::string> clips;
	std::error_code ec;
	auto consider = [&](const fs::directory_entry &entry) {
		std::error_code e;
		if (!entry.is_regular_file(e)) {
			return;
		}
		const std::string path = fromPath(entry.path());
		const std::string name = lower(fromPath(entry.path().filename()));
		if (!extensions.count(lower(fromPath(entry.path().extension())))) {
			return;
		}
		// What a conversion made.
		for (const char *tag : {".hap.mov", ".hapa.mov", ".hapq.mov", ".partial"}) {
			if (name.size() > std::string(tag).size() &&
			    name.compare(name.size() - std::string(tag).size(), std::string::npos, tag) == 0) {
				return;
			}
		}
		clips.push_back(path);
	};
	if (recursive) {
		for (fs::recursive_directory_iterator it(toPath(folder), fs::directory_options::skip_permission_denied, ec), end;
		     !ec && it != end; it.increment(ec)) {
			consider(*it);
		}
	} else {
		for (fs::directory_iterator it(toPath(folder), fs::directory_options::skip_permission_denied, ec), end;
		     !ec && it != end; it.increment(ec)) {
			consider(*it);
		}
	}
	std::sort(clips.begin(), clips.end());
	return clips;
}

std::vector<ConvertResult> convertFolder(const std::string &folder, bool recursive, const ConvertOptions &options,
					 const FolderProgressFn &progress)
{
	const std::vector<std::string> clips = findClips(folder, recursive);
	std::vector<ConvertResult> results;
	for (size_t i = 0; i < clips.size(); ++i) {
		ConvertOptions each = options;
		// Under an output folder, keep the layout below the source folder.
		if (!options.outputDir.empty()) {
			std::error_code ec;
			const fs::path rel = fs::relative(toPath(clips[i]).parent_path(), toPath(folder), ec);
			if (!ec) {
				each.outputDir = fromPath(toPath(options.outputDir) / rel);
			}
		}
		bool cancelled = false;
		ConvertResult r = convertToHap(clips[i], each, [&](double fraction) {
			if (progress && !progress(i, clips.size(), clips[i], fraction)) {
				cancelled = true;
				return false;
			}
			return true;
		});
		results.push_back(std::move(r));
		if (cancelled) {
			break;
		}
	}
	return results;
}

} // namespace pm::clip
