#pragma once

// The projection-mapping data model, following the surface / outputs /
// slices structure used by media servers:
//
//   Surface (the OBS canvas)
//    +- Output: one window on one physical monitor
//        +- Slice: an input quad on the surface mapped onto an output quad
//                  in the window
//
// One CRT per monitor is one output with one slice. A 2x2 video-wall
// splitter is one output with four slices. Coordinates are normalized
// (0..1) so layouts survive canvas and monitor resolution changes.

#include "core/geometry.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace pm {

struct Slice {
	std::string name;
	bool enabled = true;
	Quad input = rectQuad(0, 0, 1, 1);  // normalized surface coordinates
	Quad output = rectQuad(0, 0, 1, 1); // normalized output-window coordinates
};

enum class OutputKind {
	Projection, // shows its slices, fullscreen, cursor hidden
	Preview,    // shows the whole surface with every slice outlined
};

struct MonitorRef {
	std::string devicePath; // stable identity of the monitor connector
	std::string label;      // human-readable, only for display
};

struct Output {
	std::string id;
	std::string name;
	OutputKind kind = OutputKind::Projection;
	bool enabled = true;
	MonitorRef monitor;
	std::vector<Slice> slices;
};

struct Layout {
	std::vector<Output> outputs;

	Output *find(const std::string &id);
	const Output *find(const std::string &id) const;
	std::string uniqueId(const std::string &prefix) const;
};

// Render-ready form of an output, built on the UI thread and handed to the
// graphics thread as an immutable snapshot.
struct SliceRender {
	Quad output;        // normalized window coordinates
	Mat3 outputToInput; // normalized window -> normalized surface
};

struct OverlayQuad {
	Quad input; // normalized surface coordinates
	int colorIndex = 0;
};

struct OutputRender {
	OutputKind kind = OutputKind::Projection;
	bool testPattern = false;
	std::vector<SliceRender> slices;  // projection outputs
	std::vector<OverlayQuad> overlay; // preview outputs: all projection slices
};

OutputRender buildRender(const Layout &layout, const Output &output, bool testPattern);

// Colour (0xRRGGBB) identifying the n-th projection output, shared by the
// arrangement editor and the preview overlay.
uint32_t outputColor(int index);

// Position of an output among projection outputs, or -1.
int projectionIndex(const Layout &layout, const std::string &outputId);

struct Size {
	double width = 0.0;
	double height = 0.0;
};

// Arranges rectangles of the given pixel sizes left to right in rows across
// a canvas, at native size when they fit and uniformly scaled down when not.
// Returns normalized rects in input order. Used for one-click setup.
std::vector<Quad> arrangeOnCanvas(const std::vector<Size> &sizes, Size canvas);

struct Rect {
	double x = 0.0;
	double y = 0.0;
	double width = 0.0;
	double height = 0.0;
};

// Mirrors the displays' desktop arrangement (as set in the OS display
// settings) onto the canvas: same relative positions, uniformly scaled to
// fit, anchored top-left. Edges within alignTolerance desktop pixels of
// each other are treated as aligned, since hand-arranged desktops are
// rarely pixel exact. Returns normalized rects in input order.
std::vector<Quad> arrangeLikeDesktop(const std::vector<Rect> &desktop, Size canvas, double alignTolerance = 32.0);

struct CanvasFit {
	Size canvas;              // new canvas size in pixels (even, within maxSide)
	std::vector<Quad> inputs; // slice inputs renormalized to the new canvas
};

// Resizes the canvas to the bounding box of the given slice inputs, scaled
// so that no slice is shown below its display's native resolution, keeping
// the arrangement. `native` is each slice's target size in pixels.
CanvasFit fitCanvasToSlices(const std::vector<Quad> &inputs, const std::vector<Size> &native, Size canvas,
			    double maxSide = 16384.0);

} // namespace pm
