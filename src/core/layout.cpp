#include "core/layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace pm {

Output *Layout::find(const std::string &id)
{
	return const_cast<Output *>(static_cast<const Layout *>(this)->find(id));
}

const Output *Layout::find(const std::string &id) const
{
	for (const Output &o : outputs) {
		if (o.id == id) {
			return &o;
		}
	}
	return nullptr;
}

std::string Layout::uniqueId(const std::string &prefix) const
{
	for (int n = 1;; ++n) {
		std::string id = prefix + "-" + std::to_string(n);
		if (!find(id)) {
			return id;
		}
	}
}

OutputRender buildRender(const Layout &layout, const Output &output, bool testPattern)
{
	OutputRender r;
	r.kind = output.kind;
	r.testPattern = testPattern;

	if (output.kind == OutputKind::Preview) {
		int color = 0;
		for (const Output &o : layout.outputs) {
			if (o.kind != OutputKind::Projection) {
				continue;
			}
			for (const Slice &s : o.slices) {
				if (s.enabled) {
					r.overlay.push_back({s.input, color});
				}
			}
			++color;
		}
		return r;
	}

	for (const Slice &s : output.slices) {
		// Concave or self-intersecting quads would render folded through
		// the two-triangle strip, so they are skipped rather than drawn.
		if (!s.enabled || !isConvex(s.output) || !isConvex(s.input)) {
			continue;
		}
		if (auto h = quadToQuad(s.output, s.input)) {
			r.slices.push_back({s.output, *h});
		}
	}
	return r;
}

uint32_t outputColor(int index)
{
	static constexpr std::array<uint32_t, 8> palette = {
		0x2196F3, 0xFF9800, 0x4CAF50, 0xE91E63, 0xFFEB3B, 0x9C27B0, 0x00BCD4, 0x8BC34A,
	};
	if (index < 0) {
		return 0x9E9E9E;
	}
	return palette[index % palette.size()];
}

int projectionIndex(const Layout &layout, const std::string &outputId)
{
	int index = 0;
	for (const Output &o : layout.outputs) {
		if (o.kind != OutputKind::Projection) {
			continue;
		}
		if (o.id == outputId) {
			return index;
		}
		++index;
	}
	return -1;
}

std::vector<Quad> arrangeOnCanvas(const std::vector<Size> &sizes, Size canvas)
{
	std::vector<Quad> result;
	if (sizes.empty() || canvas.width <= 0 || canvas.height <= 0) {
		return result;
	}

	// Shelf packing at a given scale; returns false if it overflows.
	auto pack = [&](double scale, std::vector<Quad> &out) {
		out.clear();
		double x = 0, y = 0, rowHeight = 0;
		for (const Size &s : sizes) {
			double w = s.width * scale, h = s.height * scale;
			if (x > 0 && x + w > canvas.width + 1e-9) {
				x = 0;
				y += rowHeight;
				rowHeight = 0;
			}
			if (w > canvas.width + 1e-9 || y + h > canvas.height + 1e-9) {
				return false;
			}
			out.push_back(rectQuad(x / canvas.width, y / canvas.height, w / canvas.width, h / canvas.height));
			x += w;
			rowHeight = std::max(rowHeight, h);
		}
		return true;
	};

	if (pack(1.0, result)) {
		return result;
	}
	// Binary search the largest scale that fits.
	double lo = 0.0, hi = 1.0;
	for (int i = 0; i < 40; ++i) {
		double mid = (lo + hi) / 2;
		std::vector<Quad> trial;
		if (pack(mid, trial)) {
			lo = mid;
		} else {
			hi = mid;
		}
	}
	pack(lo, result);
	return result;
}

namespace {

// Groups values lying within tolerance of the smallest value in their group
// and snaps the group onto that value. Sorting first makes the result
// independent of input order; measuring from the group start (not the
// previous value) stops long chains from collapsing together.
void alignValues(const std::vector<double *> &values, double tolerance)
{
	std::vector<double *> sorted = values;
	std::sort(sorted.begin(), sorted.end(), [](const double *a, const double *b) { return *a < *b; });
	double groupStart = 0.0;
	for (size_t i = 0; i < sorted.size(); ++i) {
		if (i == 0 || *sorted[i] - groupStart > tolerance) {
			groupStart = *sorted[i];
		}
		*sorted[i] = groupStart;
	}
}

} // namespace

std::vector<Quad> arrangeLikeDesktop(const std::vector<Rect> &desktop, Size canvas, double alignTolerance)
{
	std::vector<Quad> result;
	if (desktop.empty() || canvas.width <= 0 || canvas.height <= 0) {
		return result;
	}

	// Align near-equal edges, then rebuild sizes from the aligned edges.
	struct Edges {
		double left, top, right, bottom;
	};
	std::vector<Edges> edges;
	for (const Rect &r : desktop) {
		edges.push_back({r.x, r.y, r.x + r.width, r.y + r.height});
	}
	std::vector<double *> xs, ys;
	for (Edges &e : edges) {
		xs.push_back(&e.left);
		xs.push_back(&e.right);
		ys.push_back(&e.top);
		ys.push_back(&e.bottom);
	}
	alignValues(xs, alignTolerance);
	alignValues(ys, alignTolerance);

	double minX = edges[0].left, minY = edges[0].top, maxX = edges[0].right, maxY = edges[0].bottom;
	for (const Edges &e : edges) {
		minX = std::min(minX, e.left);
		minY = std::min(minY, e.top);
		maxX = std::max(maxX, e.right);
		maxY = std::max(maxY, e.bottom);
	}
	double spanW = std::max(1.0, maxX - minX), spanH = std::max(1.0, maxY - minY);
	double scale = std::min({1.0, canvas.width / spanW, canvas.height / spanH});

	for (const Edges &e : edges) {
		double x = (e.left - minX) * scale, y = (e.top - minY) * scale;
		double w = std::max(1.0, (e.right - e.left) * scale), h = std::max(1.0, (e.bottom - e.top) * scale);
		result.push_back(rectQuad(x / canvas.width, y / canvas.height, w / canvas.width, h / canvas.height));
	}
	return result;
}

CanvasFit fitCanvasToSlices(const std::vector<Quad> &inputs, const std::vector<Size> &native, Size canvas,
			    double maxSide)
{
	CanvasFit fit{canvas, inputs};
	if (inputs.empty() || inputs.size() != native.size() || canvas.width <= 0 || canvas.height <= 0) {
		return fit;
	}

	// Bounding box of all slices, normalized.
	auto first = quadBounds(inputs[0]);
	double minX = first[0], minY = first[1], maxX = first[0] + first[2], maxY = first[1] + first[3];
	// Canvas pixels per current canvas pixel needed for native resolution.
	double scale = 0.0;
	for (size_t i = 0; i < inputs.size(); ++i) {
		auto b = quadBounds(inputs[i]);
		minX = std::min(minX, b[0]);
		minY = std::min(minY, b[1]);
		maxX = std::max(maxX, b[0] + b[2]);
		maxY = std::max(maxY, b[1] + b[3]);
		if (b[2] > 0 && b[3] > 0) {
			scale = std::max({scale, native[i].width / (b[2] * canvas.width),
					  native[i].height / (b[3] * canvas.height)});
		}
	}
	const double spanX = maxX - minX, spanY = maxY - minY;
	if (scale <= 0 || spanX <= 0 || spanY <= 0) {
		return fit;
	}

	double width = spanX * canvas.width * scale;
	double height = spanY * canvas.height * scale;
	const double shrink = std::min({1.0, maxSide / width, maxSide / height});
	auto even = [](double v) { return std::max(2.0, 2.0 * std::round(v / 2.0)); };
	fit.canvas = {even(width * shrink), even(height * shrink)};

	for (Quad &q : fit.inputs) {
		for (Vec2 &p : q) {
			p = {(p.x - minX) / spanX, (p.y - minY) / spanY};
		}
	}
	return fit;
}

} // namespace pm
