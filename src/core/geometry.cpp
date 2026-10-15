#include "core/geometry.hpp"

#include <algorithm>
#include <cmath>

namespace pm {

namespace {
constexpr double kEpsilon = 1e-12;
}

Quad rectQuad(double x, double y, double w, double h)
{
	return {Vec2{x, y}, Vec2{x + w, y}, Vec2{x + w, y + h}, Vec2{x, y + h}};
}

std::array<double, 4> quadBounds(const Quad &q)
{
	double minX = q[0].x, maxX = q[0].x, minY = q[0].y, maxY = q[0].y;
	for (const Vec2 &p : q) {
		minX = std::min(minX, p.x);
		maxX = std::max(maxX, p.x);
		minY = std::min(minY, p.y);
		maxY = std::max(maxY, p.y);
	}
	return {minX, minY, maxX - minX, maxY - minY};
}

Vec2 Mat3::apply(Vec2 p) const
{
	const Mat3 &a = *this;
	double x = a(0, 0) * p.x + a(0, 1) * p.y + a(0, 2);
	double y = a(1, 0) * p.x + a(1, 1) * p.y + a(1, 2);
	double w = a(2, 0) * p.x + a(2, 1) * p.y + a(2, 2);
	// Points on the horizon line (w == 0) map to infinity; clamp so callers
	// get a large finite value instead of inf/NaN.
	if (std::abs(w) < kEpsilon) {
		w = w < 0 ? -kEpsilon : kEpsilon;
	}
	return {x / w, y / w};
}

Mat3 multiply(const Mat3 &a, const Mat3 &b)
{
	Mat3 r;
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			r(i, j) = a(i, 0) * b(0, j) + a(i, 1) * b(1, j) + a(i, 2) * b(2, j);
		}
	}
	return r;
}

std::optional<Mat3> invert(const Mat3 &a)
{
	double c00 = a(1, 1) * a(2, 2) - a(1, 2) * a(2, 1);
	double c01 = a(1, 2) * a(2, 0) - a(1, 0) * a(2, 2);
	double c02 = a(1, 0) * a(2, 1) - a(1, 1) * a(2, 0);
	double det = a(0, 0) * c00 + a(0, 1) * c01 + a(0, 2) * c02;
	if (std::abs(det) < kEpsilon) {
		return std::nullopt;
	}

	double s = 1.0 / det;
	Mat3 r;
	r(0, 0) = c00 * s;
	r(0, 1) = (a(0, 2) * a(2, 1) - a(0, 1) * a(2, 2)) * s;
	r(0, 2) = (a(0, 1) * a(1, 2) - a(0, 2) * a(1, 1)) * s;
	r(1, 0) = c01 * s;
	r(1, 1) = (a(0, 0) * a(2, 2) - a(0, 2) * a(2, 0)) * s;
	r(1, 2) = (a(0, 2) * a(1, 0) - a(0, 0) * a(1, 2)) * s;
	r(2, 0) = c02 * s;
	r(2, 1) = (a(0, 1) * a(2, 0) - a(0, 0) * a(2, 1)) * s;
	r(2, 2) = (a(0, 0) * a(1, 1) - a(0, 1) * a(1, 0)) * s;
	return r;
}

// Heckbert, Fundamentals of Texture Mapping and Image Warping (1989), 2.2.3.
std::optional<Mat3> unitSquareToQuad(const Quad &q)
{
	const double x0 = q[0].x, y0 = q[0].y;
	const double x1 = q[1].x, y1 = q[1].y;
	const double x2 = q[2].x, y2 = q[2].y;
	const double x3 = q[3].x, y3 = q[3].y;

	const double sx = x0 - x1 + x2 - x3;
	const double sy = y0 - y1 + y2 - y3;

	Mat3 r;
	if (std::abs(sx) < kEpsilon && std::abs(sy) < kEpsilon) {
		// Parallelogram: affine.
		r.m = {x1 - x0, x3 - x0, x0, y1 - y0, y3 - y0, y0, 0.0, 0.0, 1.0};
	} else {
		const double dx1 = x1 - x2, dx2 = x3 - x2;
		const double dy1 = y1 - y2, dy2 = y3 - y2;
		const double det = dx1 * dy2 - dx2 * dy1;
		if (std::abs(det) < kEpsilon) {
			return std::nullopt;
		}
		const double g = (sx * dy2 - dx2 * sy) / det;
		const double h = (dx1 * sy - sx * dy1) / det;
		r.m = {x1 - x0 + g * x1, x3 - x0 + h * x3, x0, y1 - y0 + g * y1, y3 - y0 + h * y3, y0, g, h, 1.0};
	}

	if (!invert(r)) {
		return std::nullopt;
	}
	return r;
}

std::optional<Mat3> quadToQuad(const Quad &from, const Quad &to)
{
	auto squareToFrom = unitSquareToQuad(from);
	auto squareToTo = unitSquareToQuad(to);
	if (!squareToFrom || !squareToTo) {
		return std::nullopt;
	}
	auto fromToSquare = invert(*squareToFrom);
	if (!fromToSquare) {
		return std::nullopt;
	}
	return multiply(*squareToTo, *fromToSquare);
}

bool isConvex(const Quad &q)
{
	// Cross products scale with the square of the quad size, so compare
	// against a tolerance relative to it.
	auto bounds = quadBounds(q);
	const double size = std::max(bounds[2], bounds[3]);
	if (size <= 0) {
		return false;
	}
	const double tolerance = 1e-9 * size * size;

	int sign = 0;
	for (size_t i = 0; i < 4; ++i) {
		const Vec2 &a = q[i];
		const Vec2 &b = q[(i + 1) % 4];
		const Vec2 &c = q[(i + 2) % 4];
		double cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
		if (std::abs(cross) < tolerance) {
			return false;
		}
		int s = cross > 0 ? 1 : -1;
		if (sign == 0) {
			sign = s;
		} else if (s != sign) {
			return false;
		}
	}
	return true;
}

Quad remapToBounds(const Quad &q, double x, double y, double w, double h)
{
	auto b = quadBounds(q);
	Quad r;
	for (size_t i = 0; i < 4; ++i) {
		double u = b[2] > 0 ? (q[i].x - b[0]) / b[2] : 0.0;
		double v = b[3] > 0 ? (q[i].y - b[1]) / b[3] : 0.0;
		r[i] = {x + u * w, y + v * h};
	}
	return r;
}

Quad fitQuad(double srcW, double srcH, double dstW, double dstH)
{
	if (srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0) {
		return rectQuad(0, 0, dstW, dstH);
	}
	double scale = std::min(dstW / srcW, dstH / srcH);
	double w = srcW * scale;
	double h = srcH * scale;
	return rectQuad((dstW - w) / 2.0, (dstH - h) / 2.0, w, h);
}

} // namespace pm
