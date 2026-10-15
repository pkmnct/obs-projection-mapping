#pragma once

// Pure geometry for projection mapping. No OBS or Qt dependencies so it can
// be unit tested standalone and moved into an OBS fork unchanged.

#include <array>
#include <optional>

namespace pm {

struct Vec2 {
	double x = 0.0;
	double y = 0.0;
};

// Corner order is always top-left, top-right, bottom-right, bottom-left.
using Quad = std::array<Vec2, 4>;

Quad rectQuad(double x, double y, double w, double h);

// Axis-aligned bounds of a quad as {x, y, w, h}.
std::array<double, 4> quadBounds(const Quad &q);

// Row-major 3x3 matrix acting on column vectors (x, y, 1).
struct Mat3 {
	std::array<double, 9> m{1, 0, 0, 0, 1, 0, 0, 0, 1};

	double operator()(int row, int col) const { return m[row * 3 + col]; }
	double &operator()(int row, int col) { return m[row * 3 + col]; }

	// Applies the projective transform, including the divide by w.
	Vec2 apply(Vec2 p) const;
};

Mat3 multiply(const Mat3 &a, const Mat3 &b);
std::optional<Mat3> invert(const Mat3 &a);

// Homography taking the unit square (0,0)-(1,1) onto q, corner for corner.
std::optional<Mat3> unitSquareToQuad(const Quad &q);

// Homography taking one quad onto another, corner for corner. Fails when
// either quad is degenerate (three collinear corners).
std::optional<Mat3> quadToQuad(const Quad &from, const Quad &to);

// True when the quad is strictly convex and not self-intersecting, which is
// the condition for a well-behaved projective mapping across its interior.
bool isConvex(const Quad &q);

// Moves and scales a quad so its bounding box becomes (x, y, w, h), keeping
// its shape (e.g. a corner-pin warp) intact.
Quad remapToBounds(const Quad &q, double x, double y, double w, double h);

// Largest rect with the source aspect ratio centered inside dstW x dstH,
// returned as a quad in dst units (letterbox / pillarbox).
Quad fitQuad(double srcW, double srcH, double dstW, double dstH);

} // namespace pm
