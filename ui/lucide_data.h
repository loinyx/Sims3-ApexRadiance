#pragma once
// Lucide icons (ISC License, Copyright (c) Lucide Icons and Contributors; full text in third_party/lucide/LICENSE).
// The elements of third_party/lucide/icons/<name>.svg copied as data (no build step): every icon is a 24x24 viewBox
// drawn as strokes (fill none, stroke-width 2, round caps and joins) made of path (d as in the file), circle, rect and
// line elements; `filled` marks the few elements with fill="currentColor" (the dots of palette). Only the icons the
// menu uses are here, in the order of ApexUi::IconId (ui/icons.h). To add one: copy its elements from the .svg by
// hand, append it to kIcons and to IconId.

namespace ApexUi::LucideData {

enum class Kind : unsigned char { Path, Circle, Rect, Line };

// Path: d. Circle: v = cx, cy, r. Rect: v = x, y, width, height, rx. Line: v = x1, y1, x2, y2.
struct Element {
    Kind kind;
    const char* d;
    float v[5];
    bool filled;
};
struct IconData {
    const char* name; // the Lucide file name
    const Element* elements;
    int count;
};

// activity.svg
inline constexpr Element kActivity[] = {
    {Kind::Path, "M22 12h-2.48a2 2 0 0 0-1.93 1.46l-2.35 8.36a.25.25 0 0 1-.48 0L9.24 2.18a.25.25 0 0 0-.48 0l-2.35 8.36A2 2 0 0 1 4.49 12H2", {}, false},
};
// aperture.svg
inline constexpr Element kAperture[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Path, "m14.31 8 5.74 9.94", {}, false},
    {Kind::Path, "M9.69 8h11.48", {}, false},
    {Kind::Path, "m7.38 12 5.74-9.94", {}, false},
    {Kind::Path, "M9.69 16 3.95 6.06", {}, false},
    {Kind::Path, "M14.31 16H2.83", {}, false},
    {Kind::Path, "m16.62 12-5.74 9.94", {}, false},
};
// app-window.svg
inline constexpr Element kAppWindow[] = {
    {Kind::Rect, nullptr, {2.0f, 4.0f, 20.0f, 16.0f, 2.0f}, false},
    {Kind::Path, "M10 4v4", {}, false},
    {Kind::Path, "M2 8h20", {}, false},
    {Kind::Path, "M6 4v4", {}, false},
};
// armchair.svg
inline constexpr Element kArmchair[] = {
    {Kind::Path, "M19 9V6a2 2 0 0 0-2-2H7a2 2 0 0 0-2 2v3", {}, false},
    {Kind::Path, "M3 16a2 2 0 0 0 2 2h14a2 2 0 0 0 2-2v-5a2 2 0 0 0-4 0v1.5a.5.5 0 0 1-.5.5h-9a.5.5 0 0 1-.5-.5V11a2 2 0 0 0-4 0z", {}, false},
    {Kind::Path, "M5 18v2", {}, false},
    {Kind::Path, "M19 18v2", {}, false},
};
// blend.svg
inline constexpr Element kBlend[] = {
    {Kind::Circle, nullptr, {15.0f, 9.0f, 7.0f}, false},
    {Kind::Circle, nullptr, {9.0f, 15.0f, 7.0f}, false},
};
// bug.svg
inline constexpr Element kBug[] = {
    {Kind::Path, "M12 20v-9", {}, false},
    {Kind::Path, "M14 7a4 4 0 0 1 4 4v3a6 6 0 0 1-12 0v-3a4 4 0 0 1 4-4z", {}, false},
    {Kind::Path, "M14.12 3.88 16 2", {}, false},
    {Kind::Path, "M21 21a4 4 0 0 0-3.81-4", {}, false},
    {Kind::Path, "M21 5a4 4 0 0 1-3.55 3.97", {}, false},
    {Kind::Path, "M22 13h-4", {}, false},
    {Kind::Path, "M3 21a4 4 0 0 1 3.81-4", {}, false},
    {Kind::Path, "M3 5a4 4 0 0 0 3.55 3.97", {}, false},
    {Kind::Path, "M6 13H2", {}, false},
    {Kind::Path, "m8 2 1.88 1.88", {}, false},
    {Kind::Path, "M9 7.13V6a3 3 0 1 1 6 0v1.13", {}, false},
};
// camera.svg
inline constexpr Element kCamera[] = {
    {Kind::Path, "M13.997 4a2 2 0 0 1 1.76 1.05l.486.9A2 2 0 0 0 18.003 7H20a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V9a2 2 0 0 1 2-2h1.997a2 2 0 0 0 1.759-1.048l.489-.904A2 2 0 0 1 10.004 4z", {}, false},
    {Kind::Circle, nullptr, {12.0f, 13.0f, 3.0f}, false},
};
// chevron-down.svg
inline constexpr Element kChevronDown[] = {
    {Kind::Path, "m6 9 6 6 6-6", {}, false},
};
// chevron-right.svg
inline constexpr Element kChevronRight[] = {
    {Kind::Path, "m9 18 6-6-6-6", {}, false},
};
// circle-check.svg
inline constexpr Element kCircleCheck[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Path, "m16 9-5.5 5.5L8 12", {}, false},
};
// circle-dashed.svg
inline constexpr Element kCircleDashed[] = {
    {Kind::Path, "M10.1 2.182a10 10 0 0 1 3.8 0", {}, false},
    {Kind::Path, "M13.9 21.818a10 10 0 0 1-3.8 0", {}, false},
    {Kind::Path, "M17.609 3.721a10 10 0 0 1 2.69 2.7", {}, false},
    {Kind::Path, "M2.182 13.9a10 10 0 0 1 0-3.8", {}, false},
    {Kind::Path, "M20.279 17.609a10 10 0 0 1-2.7 2.69", {}, false},
    {Kind::Path, "M21.818 10.1a10 10 0 0 1 0 3.8", {}, false},
    {Kind::Path, "M3.721 6.391a10 10 0 0 1 2.7-2.69", {}, false},
    {Kind::Path, "M6.391 20.279a10 10 0 0 1-2.69-2.7", {}, false},
};
// columns-2.svg
inline constexpr Element kColumns2[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 18.0f, 18.0f, 2.0f}, false},
    {Kind::Path, "M12 3v18", {}, false},
};
// contrast.svg
inline constexpr Element kContrast[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Path, "M12 18a6 6 0 0 0 0-12v12z", {}, false},
};
// crosshair.svg
inline constexpr Element kCrosshair[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Line, nullptr, {22.0f, 12.0f, 18.0f, 12.0f}, false},
    {Kind::Line, nullptr, {6.0f, 12.0f, 2.0f, 12.0f}, false},
    {Kind::Line, nullptr, {12.0f, 6.0f, 12.0f, 2.0f}, false},
    {Kind::Line, nullptr, {12.0f, 22.0f, 12.0f, 18.0f}, false},
};
// download.svg
inline constexpr Element kDownload[] = {
    {Kind::Path, "M12 15V3", {}, false},
    {Kind::Path, "M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4", {}, false},
    {Kind::Path, "m7 10 5 5 5-5", {}, false},
};
// droplet.svg
inline constexpr Element kDroplet[] = {
    {Kind::Path, "M12 22a7 7 0 0 0 7-7c0-2-1-3.9-3-5.5s-3.5-4-4-6.5c-.5 2.5-2 4.9-4 6.5C6 11.1 5 13 5 15a7 7 0 0 0 7 7z", {}, false},
};
// external-link.svg
inline constexpr Element kExternalLink[] = {
    {Kind::Path, "M15 3h6v6", {}, false},
    {Kind::Path, "M10 14 21 3", {}, false},
    {Kind::Path, "M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6", {}, false},
};
// fence.svg
inline constexpr Element kFence[] = {
    {Kind::Path, "M4 3 2 5v15c0 .6.4 1 1 1h2c.6 0 1-.4 1-1V5Z", {}, false},
    {Kind::Path, "M6 8h4", {}, false},
    {Kind::Path, "M6 18h4", {}, false},
    {Kind::Path, "m12 3-2 2v15c0 .6.4 1 1 1h2c.6 0 1-.4 1-1V5Z", {}, false},
    {Kind::Path, "M14 8h4", {}, false},
    {Kind::Path, "M14 18h4", {}, false},
    {Kind::Path, "m20 3-2 2v15c0 .6.4 1 1 1h2c.6 0 1-.4 1-1V5Z", {}, false},
};
// heart.svg
inline constexpr Element kHeart[] = {
    {Kind::Path, "M2 9.5a5.5 5.5 0 0 1 9.591-3.676.56.56 0 0 0 .818 0A5.49 5.49 0 0 1 22 9.5c0 2.29-1.5 4-3 5.5l-5.492 5.313a2 2 0 0 1-3 .019L5 15c-1.5-1.5-3-3.2-3-5.5", {}, false},
};
// house.svg
inline constexpr Element kHouse[] = {
    {Kind::Path, "M15 21v-8a1 1 0 0 0-1-1h-4a1 1 0 0 0-1 1v8", {}, false},
    {Kind::Path, "M3 10a2 2 0 0 1 .709-1.528l7-6a2 2 0 0 1 2.582 0l7 6A2 2 0 0 1 21 10v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z", {}, false},
};
// image.svg
inline constexpr Element kImage[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 18.0f, 18.0f, 2.0f}, false},
    {Kind::Circle, nullptr, {9.0f, 9.0f, 2.0f}, false},
    {Kind::Path, "m21 15-3.086-3.086a2 2 0 0 0-2.828 0L6 21", {}, false},
};
// info.svg
inline constexpr Element kInfo[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Path, "M12 16v-4", {}, false},
    {Kind::Path, "M12 8h.01", {}, false},
};
// keyboard.svg
inline constexpr Element kKeyboard[] = {
    {Kind::Path, "M10 8h.01", {}, false},
    {Kind::Path, "M12 12h.01", {}, false},
    {Kind::Path, "M14 8h.01", {}, false},
    {Kind::Path, "M16 12h.01", {}, false},
    {Kind::Path, "M18 8h.01", {}, false},
    {Kind::Path, "M6 8h.01", {}, false},
    {Kind::Path, "M7 16h10", {}, false},
    {Kind::Path, "M8 12h.01", {}, false},
    {Kind::Rect, nullptr, {2.0f, 4.0f, 20.0f, 16.0f, 2.0f}, false},
};
// land-plot.svg
inline constexpr Element kLandPlot[] = {
    {Kind::Path, "m12 8 6-3-6-3v10", {}, false},
    {Kind::Path, "m8 11.99-5.5 3.14a1 1 0 0 0 0 1.74l8.5 4.86a2 2 0 0 0 2 0l8.5-4.86a1 1 0 0 0 0-1.74L16 12", {}, false},
    {Kind::Path, "m6.49 12.85 11.02 6.3", {}, false},
    {Kind::Path, "M17.51 12.85 6.5 19.15", {}, false},
};
// layers.svg
inline constexpr Element kLayers[] = {
    {Kind::Path, "M12.83 2.18a2 2 0 0 0-1.66 0L2.6 6.08a1 1 0 0 0 0 1.83l8.58 3.91a2 2 0 0 0 1.66 0l8.58-3.9a1 1 0 0 0 0-1.83z", {}, false},
    {Kind::Path, "M2 12a1 1 0 0 0 .58.91l8.6 3.91a2 2 0 0 0 1.65 0l8.58-3.9A1 1 0 0 0 22 12", {}, false},
    {Kind::Path, "M2 17a1 1 0 0 0 .58.91l8.6 3.91a2 2 0 0 0 1.65 0l8.58-3.9A1 1 0 0 0 22 17", {}, false},
};
// layout-dashboard.svg
inline constexpr Element kLayoutDashboard[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 7.0f, 9.0f, 1.0f}, false},
    {Kind::Rect, nullptr, {14.0f, 3.0f, 7.0f, 5.0f, 1.0f}, false},
    {Kind::Rect, nullptr, {14.0f, 12.0f, 7.0f, 9.0f, 1.0f}, false},
    {Kind::Rect, nullptr, {3.0f, 16.0f, 7.0f, 5.0f, 1.0f}, false},
};
// lightbulb.svg
inline constexpr Element kLightbulb[] = {
    {Kind::Path, "M15 14c.2-1 .7-1.7 1.5-2.5 1-.9 1.5-2.2 1.5-3.5A6 6 0 0 0 6 8c0 1 .2 2.2 1.5 3.5.7.7 1.3 1.5 1.5 2.5", {}, false},
    {Kind::Path, "M9 18h6", {}, false},
    {Kind::Path, "M10 22h4", {}, false},
};
// list-checks.svg
inline constexpr Element kListChecks[] = {
    {Kind::Path, "M13 5h8", {}, false},
    {Kind::Path, "M13 12h8", {}, false},
    {Kind::Path, "M13 19h8", {}, false},
    {Kind::Path, "m3 17 2 2 4-4", {}, false},
    {Kind::Path, "m3 7 2 2 4-4", {}, false},
};
// maximize.svg
inline constexpr Element kMaximize[] = {
    {Kind::Path, "M8 3H5a2 2 0 0 0-2 2v3", {}, false},
    {Kind::Path, "M21 8V5a2 2 0 0 0-2-2h-3", {}, false},
    {Kind::Path, "M3 16v3a2 2 0 0 0 2 2h3", {}, false},
    {Kind::Path, "M16 21h3a2 2 0 0 0 2-2v-3", {}, false},
};
// mirror-round.svg
inline constexpr Element kMirrorRound[] = {
    {Kind::Path, "M10 6.6 8.6 8", {}, false},
    {Kind::Path, "M12 18v4", {}, false},
    {Kind::Path, "M15 7.5 9.5 13", {}, false},
    {Kind::Path, "M7 22h10", {}, false},
    {Kind::Circle, nullptr, {12.0f, 10.0f, 8.0f}, false},
};
// monitor.svg
inline constexpr Element kMonitor[] = {
    {Kind::Rect, nullptr, {2.0f, 3.0f, 20.0f, 14.0f, 2.0f}, false},
    {Kind::Line, nullptr, {8.0f, 21.0f, 16.0f, 21.0f}, false},
    {Kind::Line, nullptr, {12.0f, 17.0f, 12.0f, 21.0f}, false},
};
// moon-star.svg
inline constexpr Element kMoonStar[] = {
    {Kind::Path, "M18 5h4", {}, false},
    {Kind::Path, "M20 3v4", {}, false},
    {Kind::Path, "M20.985 12.486a9 9 0 1 1-9.473-9.472c.405-.022.617.46.402.803a6 6 0 0 0 8.268 8.268c.344-.215.825-.004.803.401", {}, false},
};
// moon.svg
inline constexpr Element kMoon[] = {
    {Kind::Path, "M20.985 12.486a9 9 0 1 1-9.473-9.472c.405-.022.617.46.402.803a6 6 0 0 0 8.268 8.268c.344-.215.825-.004.803.401", {}, false},
};
// palette.svg
inline constexpr Element kPalette[] = {
    {Kind::Path, "M12 22a1 1 0 0 1 0-20 10 9 0 0 1 10 9 5 5 0 0 1-5 5h-2.25a1.75 1.75 0 0 0-1.4 2.8l.3.4a1.75 1.75 0 0 1-1.4 2.8z", {}, false},
    {Kind::Circle, nullptr, {13.5f, 6.5f, 0.5f}, true},
    {Kind::Circle, nullptr, {17.5f, 10.5f, 0.5f}, true},
    {Kind::Circle, nullptr, {6.5f, 12.5f, 0.5f}, true},
    {Kind::Circle, nullptr, {8.5f, 7.5f, 0.5f}, true},
};
// puzzle.svg
inline constexpr Element kPuzzle[] = {
    {Kind::Path, "M15.39 4.39a1 1 0 0 0 1.68-.474 2.5 2.5 0 1 1 3.014 3.015 1 1 0 0 0-.474 1.68l1.683 1.682a2.414 2.414 0 0 1 0 3.414L19.61 15.39a1 1 0 0 1-1.68-.474 2.5 2.5 0 1 0-3.014 3.015 1 1 0 0 1 .474 1.68l-1.683 1.682a2.414 2.414 0 0 1-3.414 0L8.61 19.61a1 1 0 0 0-1.68.474 2.5 2.5 0 1 1-3.014-3.015 1 1 0 0 0 .474-1.68l-1.683-1.682a2.414 2.414 0 0 1 0-3.414L4.39 8.61a1 1 0 0 1 1.68.474 2.5 2.5 0 1 0 3.014-3.015 1 1 0 0 1-.474-1.68l1.683-1.682a2.414 2.414 0 0 1 3.414 0z", {}, false},
};
// rotate-ccw.svg
inline constexpr Element kRotateCcw[] = {
    {Kind::Path, "M3 12a9 9 0 1 0 9-9 9.75 9.75 0 0 0-6.74 2.74L3 8", {}, false},
    {Kind::Path, "M3 3v5h5", {}, false},
};
// save.svg
inline constexpr Element kSave[] = {
    {Kind::Path, "M15.2 3a2 2 0 0 1 1.4.6l3.8 3.8a2 2 0 0 1 .6 1.4V19a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2z", {}, false},
    {Kind::Path, "M17 21v-7a1 1 0 0 0-1-1H8a1 1 0 0 0-1 1v7", {}, false},
    {Kind::Path, "M7 3v4a1 1 0 0 0 1 1h7", {}, false},
};
// scan.svg
inline constexpr Element kScan[] = {
    {Kind::Path, "M3 7V5a2 2 0 0 1 2-2h2", {}, false},
    {Kind::Path, "M17 3h2a2 2 0 0 1 2 2v2", {}, false},
    {Kind::Path, "M21 17v2a2 2 0 0 1-2 2h-2", {}, false},
    {Kind::Path, "M7 21H5a2 2 0 0 1-2-2v-2", {}, false},
};
// settings.svg
inline constexpr Element kSettings[] = {
    {Kind::Path, "M9.671 4.136a2.34 2.34 0 0 1 4.659 0 2.34 2.34 0 0 0 3.319 1.915 2.34 2.34 0 0 1 2.33 4.033 2.34 2.34 0 0 0 0 3.831 2.34 2.34 0 0 1-2.33 4.033 2.34 2.34 0 0 0-3.319 1.915 2.34 2.34 0 0 1-4.659 0 2.34 2.34 0 0 0-3.32-1.915 2.34 2.34 0 0 1-2.33-4.033 2.34 2.34 0 0 0 0-3.831A2.34 2.34 0 0 1 6.35 6.051a2.34 2.34 0 0 0 3.319-1.915", {}, false},
    {Kind::Circle, nullptr, {12.0f, 12.0f, 3.0f}, false},
};
// sliders-horizontal.svg
inline constexpr Element kSlidersHorizontal[] = {
    {Kind::Path, "M10 5H3", {}, false},
    {Kind::Path, "M12 19H3", {}, false},
    {Kind::Path, "M14 3v4", {}, false},
    {Kind::Path, "M16 17v4", {}, false},
    {Kind::Path, "M21 12h-9", {}, false},
    {Kind::Path, "M21 19h-5", {}, false},
    {Kind::Path, "M21 5h-7", {}, false},
    {Kind::Path, "M8 10v4", {}, false},
    {Kind::Path, "M8 12H3", {}, false},
};
// snowflake.svg
inline constexpr Element kSnowflake[] = {
    {Kind::Path, "m10 20-1.25-2.5L6 18", {}, false},
    {Kind::Path, "M10 4 8.75 6.5 6 6", {}, false},
    {Kind::Path, "m14 20 1.25-2.5L18 18", {}, false},
    {Kind::Path, "m14 4 1.25 2.5L18 6", {}, false},
    {Kind::Path, "m17 21-3-6h-4", {}, false},
    {Kind::Path, "m17 3-3 6 1.5 3", {}, false},
    {Kind::Path, "M2 12h6.5L10 9", {}, false},
    {Kind::Path, "m20 10-1.5 2 1.5 2", {}, false},
    {Kind::Path, "M22 12h-6.5L14 15", {}, false},
    {Kind::Path, "m4 10 1.5 2L4 14", {}, false},
    {Kind::Path, "m7 21 3-6-1.5-3", {}, false},
    {Kind::Path, "m7 3 3 6h4", {}, false},
};
// sparkles.svg
inline constexpr Element kSparkles[] = {
    {Kind::Path, "M11.017 2.814a1 1 0 0 1 1.966 0l1.051 5.558a2 2 0 0 0 1.594 1.594l5.558 1.051a1 1 0 0 1 0 1.966l-5.558 1.051a2 2 0 0 0-1.594 1.594l-1.051 5.558a1 1 0 0 1-1.966 0l-1.051-5.558a2 2 0 0 0-1.594-1.594l-5.558-1.051a1 1 0 0 1 0-1.966l5.558-1.051a2 2 0 0 0 1.594-1.594z", {}, false},
    {Kind::Path, "M20 2v4", {}, false},
    {Kind::Path, "M22 4h-4", {}, false},
    {Kind::Circle, nullptr, {4.0f, 20.0f, 2.0f}, false},
};
// spline.svg
inline constexpr Element kSpline[] = {
    {Kind::Circle, nullptr, {19.0f, 5.0f, 2.0f}, false},
    {Kind::Circle, nullptr, {5.0f, 19.0f, 2.0f}, false},
    {Kind::Path, "M5 17A12 12 0 0 1 17 5", {}, false},
};
// stethoscope.svg
inline constexpr Element kStethoscope[] = {
    {Kind::Path, "M11 2v2", {}, false},
    {Kind::Path, "M5 2v2", {}, false},
    {Kind::Path, "M5 3H4a2 2 0 0 0-2 2v4a6 6 0 0 0 12 0V5a2 2 0 0 0-2-2h-1", {}, false},
    {Kind::Path, "M8 15a6 6 0 0 0 12 0v-3", {}, false},
    {Kind::Circle, nullptr, {20.0f, 10.0f, 2.0f}, false},
};
// sun-medium.svg
inline constexpr Element kSunMedium[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 4.0f}, false},
    {Kind::Path, "M12 3v1", {}, false},
    {Kind::Path, "M12 20v1", {}, false},
    {Kind::Path, "M3 12h1", {}, false},
    {Kind::Path, "M20 12h1", {}, false},
    {Kind::Path, "m18.364 5.636-.707.707", {}, false},
    {Kind::Path, "m6.343 17.657-.707.707", {}, false},
    {Kind::Path, "m5.636 5.636.707.707", {}, false},
    {Kind::Path, "m17.657 17.657.707.707", {}, false},
};
// sun.svg
inline constexpr Element kSun[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 4.0f}, false},
    {Kind::Path, "M12 2v2", {}, false},
    {Kind::Path, "M12 20v2", {}, false},
    {Kind::Path, "m4.93 4.93 1.41 1.41", {}, false},
    {Kind::Path, "m17.66 17.66 1.41 1.41", {}, false},
    {Kind::Path, "M2 12h2", {}, false},
    {Kind::Path, "M20 12h2", {}, false},
    {Kind::Path, "m6.34 17.66-1.41 1.41", {}, false},
    {Kind::Path, "m19.07 4.93-1.41 1.41", {}, false},
};
// thermometer.svg
inline constexpr Element kThermometer[] = {
    {Kind::Path, "M14 4v10.54a4 4 0 1 1-4 0V4a2 2 0 0 1 4 0Z", {}, false},
};
// trees.svg
inline constexpr Element kTrees[] = {
    {Kind::Path, "M10 10v.2A3 3 0 0 1 8.9 16H5a3 3 0 0 1-1-5.8V10a3 3 0 0 1 6 0Z", {}, false},
    {Kind::Path, "M7 16v6", {}, false},
    {Kind::Path, "M13 19v3", {}, false},
    {Kind::Path, "M12 19h8.3a1 1 0 0 0 .7-1.7L18 14h.3a1 1 0 0 0 .7-1.7L16 9h.2a1 1 0 0 0 .8-1.7L13 3l-1.4 1.5", {}, false},
};
// triangle-alert.svg
inline constexpr Element kTriangleAlert[] = {
    {Kind::Path, "m21.73 18-8-14a2 2 0 0 0-3.48 0l-8 14A2 2 0 0 0 4 21h16a2 2 0 0 0 1.73-3", {}, false},
    {Kind::Path, "M12 9v4", {}, false},
    {Kind::Path, "M12 17h.01", {}, false},
};
// type.svg
inline constexpr Element kType[] = {
    {Kind::Path, "M12 4v16", {}, false},
    {Kind::Path, "M4 7V5a1 1 0 0 1 1-1h14a1 1 0 0 1 1 1v2", {}, false},
    {Kind::Path, "M9 20h6", {}, false},
};
// waves-horizontal.svg
inline constexpr Element kWavesHorizontal[] = {
    {Kind::Path, "M2 12q2.5 2 5 0t5 0 5 0 5 0", {}, false},
    {Kind::Path, "M2 19q2.5 2 5 0t5 0 5 0 5 0", {}, false},
    {Kind::Path, "M2 5q2.5 2 5 0t5 0 5 0 5 0", {}, false},
};
// wrench.svg
inline constexpr Element kWrench[] = {
    {Kind::Path, "M14.7 6.3a1 1 0 0 0 0 1.4l1.6 1.6a1 1 0 0 0 1.4 0l3.106-3.105c.32-.322.863-.22.983.218a6 6 0 0 1-8.259 7.057l-7.91 7.91a1 1 0 0 1-2.999-3l7.91-7.91a6 6 0 0 1 7.057-8.259c.438.12.54.662.219.984z", {}, false},
};
// x.svg
inline constexpr Element kX[] = {
    {Kind::Path, "M18 6 6 18", {}, false},
    {Kind::Path, "m6 6 12 12", {}, false},
};
// ---- Added by hand from Lucide SVGs for search / undo / looks / profiles / Sim Occlusion:
// their elements were entered by hand from Lucide's published icons (same 24x24 stroke format), not copied from a file
// in third_party/lucide/icons/.
// search
inline constexpr Element kSearch[] = {
    {Kind::Circle, nullptr, {11.0f, 11.0f, 8.0f}, false},
    {Kind::Path, "m21 21-4.3-4.3", {}, false},
};
// undo-2
inline constexpr Element kUndo2[] = {
    {Kind::Path, "M9 14 4 9l5-5", {}, false},
    {Kind::Path, "M4 9h10.5a5.5 5.5 0 0 1 5.5 5.5a5.5 5.5 0 0 1-5.5 5.5H11", {}, false},
};
// chevron-left
inline constexpr Element kChevronLeft[] = {
    {Kind::Path, "m15 18-6-6 6-6", {}, false},
};
// chevrons-left
inline constexpr Element kChevronsLeft[] = {
    {Kind::Path, "m11 17-5-5 5-5", {}, false},
    {Kind::Path, "m18 17-5-5 5-5", {}, false},
};
// chevrons-right
inline constexpr Element kChevronsRight[] = {
    {Kind::Path, "m6 17 5-5-5-5", {}, false},
    {Kind::Path, "m13 17 5-5-5-5", {}, false},
};
// check
inline constexpr Element kCheck[] = {
    {Kind::Path, "M20 6 9 17l-5-5", {}, false},
};
// gauge
inline constexpr Element kGauge[] = {
    {Kind::Path, "m12 14 4-4", {}, false},
    {Kind::Path, "M3.34 19a10 10 0 1 1 17.32 0", {}, false},
};
// eye
inline constexpr Element kEye[] = {
    {Kind::Path, "M2.062 12.348a1 1 0 0 1 0-.696 10.75 10.75 0 0 1 19.876 0 1 1 0 0 1 0 .696 10.75 10.75 0 0 1-19.876 0", {}, false},
    {Kind::Circle, nullptr, {12.0f, 12.0f, 3.0f}, false},
};
// bookmark
inline constexpr Element kBookmark[] = {
    {Kind::Path, "m19 21-7-4-7 4V5a2 2 0 0 1 2-2h10a2 2 0 0 1 2 2v16z", {}, false},
};
// trash-2
inline constexpr Element kTrash2[] = {
    {Kind::Path, "M3 6h18", {}, false},
    {Kind::Path, "M19 6v14c0 1-1 2-2 2H7c-1 0-2-1-2-2V6", {}, false},
    {Kind::Path, "M8 6V4c0-1 1-2 2-2h4c1 0 2 1 2 2v2", {}, false},
    {Kind::Line, nullptr, {10.0f, 11.0f, 10.0f, 17.0f}, false},
    {Kind::Line, nullptr, {14.0f, 11.0f, 14.0f, 17.0f}, false},
};
// user-round.svg
inline constexpr Element kUserRound[] = {
    {Kind::Circle, nullptr, {12.0f, 8.0f, 5.0f}, false},
    {Kind::Path, "M20 21a8 8 0 0 0-16 0", {}, false},
};

inline constexpr Element kStar[] = {
    {Kind::Path, "M11.525 2.295a.53.53 0 0 1 .95 0l2.31 4.679a2.123 2.123 0 0 0 1.595 1.16l5.166.756a.53.53 0 0 1 .294.904l-3.736 3.638a2.123 2.123 0 0 0-.611 1.878l.882 5.14a.53.53 0 0 1-.771.56l-4.618-2.428a2.122 2.122 0 0 0-1.973 0L6.396 21.01a.53.53 0 0 1-.77-.56l.881-5.139a2.122 2.122 0 0 0-.611-1.879L2.16 9.795a.53.53 0 0 1 .294-.906l5.165-.755a2.122 2.122 0 0 0 1.597-1.16z", {}, false},
};
inline constexpr Element kCoffee[] = {
    {Kind::Path, "M10 2v2", {}, false},
    {Kind::Path, "M14 2v2", {}, false},
    {Kind::Path, "M16 8a1 1 0 0 1 1 1v8a4 4 0 0 1-4 4H7a4 4 0 0 1-4-4V9a1 1 0 0 1 1-1h14a4 4 0 1 1 0 8h-1", {}, false},
    {Kind::Path, "M6 2v2", {}, false},
};
inline constexpr Element kFlower2[] = {
    {Kind::Path, "M12 5a3 3 0 1 1 3 3m-3-3a3 3 0 1 0-3 3m3-3v1M9 8a3 3 0 1 0 3 3M9 8h1m5 0a3 3 0 1 1-3 3m3-3h-1m-2 3v-1", {}, false},
    {Kind::Circle, nullptr, {12.0f, 8.0f, 2.0f}, false},
    {Kind::Path, "M12 10v12", {}, false},
    {Kind::Path, "M12 22c4.2 0 7-1.667 7-5-4.2 0-7 1.667-7 5Z", {}, false},
    {Kind::Path, "M12 22c-4.2 0-7-1.667-7-5 4.2 0 7 1.667 7 5Z", {}, false},
};
inline constexpr Element kLeaf[] = {
    {Kind::Path, "M11 20a10 10 0 0010-10 25.9 25.9 0 00-1.04-7.281 1 1 0 00-1.755-.325C15.833 5.5 13 5.5 9.8 6.1A7 7 0 0011 20", {}, false},
    {Kind::Path, "M2 21a5 5 0 012.911-4.544C7.613 15.212 8.351 15.24 11 13", {}, false},
};
inline constexpr Element kFlame[] = {
    {Kind::Path, "M12 3q1 4 4 6.5t3 5.5a1 1 0 0 1-14 0 5 5 0 0 1 1-3 1 1 0 0 0 5 0c0-2-1.5-3-1.5-5q0-2 2.5-4", {}, false},
};
inline constexpr Element kCloud[] = {
    {Kind::Path, "M17.5 19H9a7 7 0 1 1 6.71-9h1.79a4.5 4.5 0 1 1 0 9Z", {}, false},
};
inline constexpr Element kCloudMoon[] = {
    {Kind::Path, "M13 16a3 3 0 0 1 0 6H7a5 5 0 1 1 4.9-6z", {}, false},
    {Kind::Path, "M18.376 14.512a6 6 0 0 0 3.461-4.127c.148-.625-.659-.97-1.248-.714a4 4 0 0 1-5.259-5.26c.255-.589-.09-1.395-.716-1.248a6 6 0 0 0-4.594 5.36", {}, false},
};
inline constexpr Element kRainbow[] = {
    {Kind::Path, "M22 17a10 10 0 0 0-20 0", {}, false},
    {Kind::Path, "M6 17a6 6 0 0 1 12 0", {}, false},
    {Kind::Path, "M10 17a2 2 0 0 1 4 0", {}, false},
};
inline constexpr Element kMountain[] = {
    {Kind::Path, "m8 3 4 8 5-5 5 15H2L8 3z", {}, false},
};
inline constexpr Element kGem[] = {
    {Kind::Path, "M10.5 3 8 9l4 13 4-13-2.5-6", {}, false},
    {Kind::Path, "M17 3a2 2 0 0 1 1.6.8l3 4a2 2 0 0 1 .013 2.382l-7.99 10.986a2 2 0 0 1-3.247 0l-7.99-10.986A2 2 0 0 1 2.4 7.8l2.998-3.997A2 2 0 0 1 7 3z", {}, false},
    {Kind::Path, "M2 9h20", {}, false},
};
inline constexpr Element kDiamond[] = {
    {Kind::Path, "M2.7 10.3a2.41 2.41 0 0 0 0 3.41l7.59 7.59a2.41 2.41 0 0 0 3.41 0l7.59-7.59a2.41 2.41 0 0 0 0-3.41l-7.59-7.59a2.41 2.41 0 0 0-3.41 0Z", {}, false},
};
inline constexpr Element kMusic[] = {
    {Kind::Path, "M9 18V5l12-2v13", {}, false},
    {Kind::Circle, nullptr, {6.0f, 18.0f, 3.0f}, false},
    {Kind::Circle, nullptr, {18.0f, 16.0f, 3.0f}, false},
};
inline constexpr Element kHeadphones[] = {
    {Kind::Path, "M3 14h3a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-7a9 9 0 0 1 18 0v7a2 2 0 0 1-2 2h-1a2 2 0 0 1-2-2v-3a2 2 0 0 1 2-2h3", {}, false},
};
inline constexpr Element kGamepad2[] = {
    {Kind::Line, nullptr, {6.0f, 11.0f, 10.0f, 11.0f}, false},
    {Kind::Line, nullptr, {8.0f, 9.0f, 8.0f, 13.0f}, false},
    {Kind::Line, nullptr, {15.0f, 12.0f, 15.01f, 12.0f}, false},
    {Kind::Line, nullptr, {18.0f, 10.0f, 18.01f, 10.0f}, false},
    {Kind::Path, "M17.32 5H6.68a4 4 0 0 0-3.978 3.59c-.006.052-.01.101-.017.152C2.604 9.416 2 14.456 2 16a3 3 0 0 0 3 3c1 0 1.5-.5 2-1l1.414-1.414A2 2 0 0 1 9.828 16h4.344a2 2 0 0 1 1.414.586L17 18c.5.5 1 1 2 1a3 3 0 0 0 3-3c0-1.545-.604-6.584-.685-7.258-.007-.05-.011-.1-.017-.151A4 4 0 0 0 17.32 5z", {}, false},
};
inline constexpr Element kCat[] = {
    {Kind::Path, "M12 5c.67 0 1.35.09 2 .26 1.78-2 5.03-2.84 6.42-2.26 1.4.58-.42 7-.42 7 .57 1.07 1 2.24 1 3.44C21 17.9 16.97 21 12 21s-9-3-9-7.56c0-1.25.5-2.4 1-3.44 0 0-1.89-6.42-.5-7 1.39-.58 4.72.23 6.5 2.23A9.04 9.04 0 0 1 12 5Z", {}, false},
    {Kind::Path, "M8 14v.5", {}, false},
    {Kind::Path, "M16 14v.5", {}, false},
    {Kind::Path, "M11.25 16.25h1.5L12 17l-.75-.75Z", {}, false},
};
inline constexpr Element kDog[] = {
    {Kind::Path, "M11.25 16.25h1.5L12 17z", {}, false},
    {Kind::Path, "M16 14v.5", {}, false},
    {Kind::Path, "M4.42 11.247A13.152 13.152 0 0 0 4 14.556C4 18.728 7.582 21 12 21s8-2.272 8-6.444a11.702 11.702 0 0 0-.493-3.309", {}, false},
    {Kind::Path, "M8 14v.5", {}, false},
    {Kind::Path, "M8.5 8.5c-.384 1.05-1.083 2.028-2.344 2.5-1.931.722-3.576-.297-3.656-1-.113-.994 1.177-6.53 4-7 1.923-.321 3.651.845 3.651 2.235A7.497 7.497 0 0 1 14 5.277c0-1.39 1.844-2.598 3.767-2.277 2.823.47 4.113 6.006 4 7-.08.703-1.725 1.722-3.656 1-1.261-.472-1.855-1.45-2.239-2.5", {}, false},
};

inline constexpr Element kSkull[] = {
    {Kind::Path, "m12.5 17-.5-1-.5 1h1z", {}, false},
    {Kind::Path, "M15 22a1 1 0 0 0 1-1v-1a2 2 0 0 0 1.56-3.25 8 8 0 1 0-11.12 0A2 2 0 0 0 8 20v1a1 1 0 0 0 1 1z", {}, false},
    {Kind::Circle, nullptr, {15.0f, 12.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {9.0f, 12.0f, 1.0f}, false},
};
// rocket (added by hand from Lucide's rocket.svg)
inline constexpr Element kRocket[] = {
    {Kind::Path, "M4.5 16.5c-1.5 1.26-2 5-2 5s3.74-.5 5-2c.71-.84.7-2.13-.09-2.91a2.18 2.18 0 0 0-2.91-.09z", {}, false},
    {Kind::Path, "m12 15-3-3a22 22 0 0 1 2-3.95A12.88 12.88 0 0 1 22 2c0 2.72-.78 7.5-6 11a22.35 22.35 0 0 1-4 2z", {}, false},
    {Kind::Path, "M9 12H4s.55-3.03 2-4c1.62-1.08 5 0 5 0", {}, false},
    {Kind::Path, "M12 15v5s3.03-.55 4-2c1.08-1.62 0-5 0-5", {}, false},
};
// Profile icons (2026-10-05): copied from third_party/lucide/icons/<name>.svg
// bed.svg
inline constexpr Element kBed[] = {
    {Kind::Path, "M2 4v16", {}, false},
    {Kind::Path, "M2 8h18a2 2 0 0 1 2 2v10", {}, false},
    {Kind::Path, "M2 17h20", {}, false},
    {Kind::Path, "M6 8v9", {}, false},
};
// bath.svg
inline constexpr Element kBath[] = {
    {Kind::Path, "M10 4 8 6", {}, false},
    {Kind::Path, "M17 19v2", {}, false},
    {Kind::Path, "M2 12h20", {}, false},
    {Kind::Path, "M7 19v2", {}, false},
    {Kind::Path, "M9 5 7.621 3.621A2.121 2.121 0 0 0 4 5v12a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-5", {}, false},
};
// sofa.svg
inline constexpr Element kSofa[] = {
    {Kind::Path, "M20 9V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v3", {}, false},
    {Kind::Path, "M2 16a2 2 0 0 0 2 2h16a2 2 0 0 0 2-2v-5a2 2 0 0 0-4 0v1.5a.5.5 0 0 1-.5.5h-11a.5.5 0 0 1-.5-.5V11a2 2 0 0 0-4 0z", {}, false},
    {Kind::Path, "M4 18v2", {}, false},
    {Kind::Path, "M20 18v2", {}, false},
    {Kind::Path, "M12 4v9", {}, false},
};
// lamp.svg
inline constexpr Element kLamp[] = {
    {Kind::Path, "M12 12v6", {}, false},
    {Kind::Path, "M4.077 10.615A1 1 0 0 0 5 12h14a1 1 0 0 0 .923-1.385l-3.077-7.384A2 2 0 0 0 15 2H9a2 2 0 0 0-1.846 1.23Z", {}, false},
    {Kind::Path, "M8 20a2 2 0 0 1 2-2h4a2 2 0 0 1 2 2v1a1 1 0 0 1-1 1H9a1 1 0 0 1-1-1z", {}, false},
};
// lamp-desk.svg
inline constexpr Element kLampDesk[] = {
    {Kind::Path, "M10.293 2.293a1 1 0 0 1 1.414 0l2.5 2.5 5.994 1.227a1 1 0 0 1 .506 1.687l-7 7a1 1 0 0 1-1.687-.506l-1.227-5.994-2.5-2.5a1 1 0 0 1 0-1.414z", {}, false},
    {Kind::Path, "m14.207 4.793-3.414 3.414", {}, false},
    {Kind::Path, "M3 20a2 2 0 0 1 2-2h4a2 2 0 0 1 2 2v1a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1z", {}, false},
    {Kind::Path, "m9.086 6.5-4.793 4.793a1 1 0 0 0-.18 1.17L7 18", {}, false},
};
// lamp-floor.svg
inline constexpr Element kLampFloor[] = {
    {Kind::Path, "M12 10v12", {}, false},
    {Kind::Path, "M17.929 7.629A1 1 0 0 1 17 9H7a1 1 0 0 1-.928-1.371l2-5A1 1 0 0 1 9 2h6a1 1 0 0 1 .928.629z", {}, false},
    {Kind::Path, "M9 22h6", {}, false},
};
// lamp-ceiling.svg
inline constexpr Element kLampCeiling[] = {
    {Kind::Path, "M12 2v5", {}, false},
    {Kind::Path, "M14.829 15.998a3 3 0 1 1-5.658 0", {}, false},
    {Kind::Path, "M20.92 14.606A1 1 0 0 1 20 16H4a1 1 0 0 1-.92-1.394l3-7A1 1 0 0 1 7 7h10a1 1 0 0 1 .92.606z", {}, false},
};
// baby.svg
inline constexpr Element kBaby[] = {
    {Kind::Path, "M10 16c.5.3 1.2.5 2 .5s1.5-.2 2-.5", {}, false},
    {Kind::Path, "M15 12h.01", {}, false},
    {Kind::Path, "M19.38 6.813A9 9 0 0 1 20.8 10.2a2 2 0 0 1 0 3.6 9 9 0 0 1-17.6 0 2 2 0 0 1 0-3.6A9 9 0 0 1 12 3c2 0 3.5 1.1 3.5 2.5s-.9 2.5-2 2.5c-.8 0-1.5-.4-1.5-1", {}, false},
    {Kind::Path, "M9 12h.01", {}, false},
};
// users.svg
inline constexpr Element kUsers[] = {
    {Kind::Path, "M16 21v-2a4 4 0 0 0-4-4H6a4 4 0 0 0-4 4v2", {}, false},
    {Kind::Path, "M16 3.128a4 4 0 0 1 0 7.744", {}, false},
    {Kind::Path, "M22 21v-2a4 4 0 0 0-3-3.87", {}, false},
    {Kind::Circle, nullptr, {9.0f, 7.0f, 4.0f}, false},
};
// shirt.svg
inline constexpr Element kShirt[] = {
    {Kind::Path, "M20.38 3.46 16 2a4 4 0 0 1-8 0L3.62 3.46a2 2 0 0 0-1.34 2.23l.58 3.47a1 1 0 0 0 .99.84H6v10c0 1.1.9 2 2 2h8a2 2 0 0 0 2-2V10h2.15a1 1 0 0 0 .99-.84l.58-3.47a2 2 0 0 0-1.34-2.23z", {}, false},
};
// chef-hat.svg
inline constexpr Element kChefHat[] = {
    {Kind::Path, "M17 21a1 1 0 0 0 1-1v-5.35c0-.457.316-.844.727-1.041a4 4 0 0 0-2.134-7.589 5 5 0 0 0-9.186 0 4 4 0 0 0-2.134 7.588c.411.198.727.585.727 1.041V20a1 1 0 0 0 1 1Z", {}, false},
    {Kind::Path, "M6 17h12", {}, false},
};
// utensils.svg
inline constexpr Element kUtensils[] = {
    {Kind::Path, "M3 2v7c0 1.1.9 2 2 2h4a2 2 0 0 0 2-2V2", {}, false},
    {Kind::Path, "M7 2v20", {}, false},
    {Kind::Path, "M21 15V2a5 5 0 0 0-5 5v6c0 1.1.9 2 2 2h3Zm0 0v7", {}, false},
};
// cake.svg
inline constexpr Element kCake[] = {
    {Kind::Path, "M20 21v-8a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8", {}, false},
    {Kind::Path, "M4 16s.5-1 2-1 2.5 2 4 2 2.5-2 4-2 2.5 2 4 2 2-1 2-1", {}, false},
    {Kind::Path, "M2 21h20", {}, false},
    {Kind::Path, "M7 8v3", {}, false},
    {Kind::Path, "M12 8v3", {}, false},
    {Kind::Path, "M17 8v3", {}, false},
    {Kind::Path, "M7 4h.01", {}, false},
    {Kind::Path, "M12 4h.01", {}, false},
    {Kind::Path, "M17 4h.01", {}, false},
};
// wine.svg
inline constexpr Element kWine[] = {
    {Kind::Path, "M8 22h8", {}, false},
    {Kind::Path, "M7 10h10", {}, false},
    {Kind::Path, "M12 15v7", {}, false},
    {Kind::Path, "M12 15a5 5 0 0 0 5-5c0-2-.5-4-2-8H9c-1.5 4-2 6-2 8a5 5 0 0 0 5 5Z", {}, false},
};
// guitar.svg
inline constexpr Element kGuitar[] = {
    {Kind::Path, "m11.9 12.1 4.514-4.514", {}, false},
    {Kind::Path, "M20.1 2.3a1 1 0 0 0-1.4 0l-1.114 1.114A2 2 0 0 0 17 4.828v1.344a2 2 0 0 1-.586 1.414A2 2 0 0 1 17.828 7h1.344a2 2 0 0 0 1.414-.586L21.7 5.3a1 1 0 0 0 0-1.4z", {}, false},
    {Kind::Path, "m6 16 2 2", {}, false},
    {Kind::Path, "M8.23 9.85A3 3 0 0 1 11 8a5 5 0 0 1 5 5 3 3 0 0 1-1.85 2.77l-.92.38A2 2 0 0 0 12 18a4 4 0 0 1-4 4 6 6 0 0 1-6-6 4 4 0 0 1 4-4 2 2 0 0 0 1.85-1.23z", {}, false},
};
// book-open.svg
inline constexpr Element kBookOpen[] = {
    {Kind::Path, "M12 5v16", {}, false},
    {Kind::Path, "M20.001 19A2 2 0 0022 17V5a2 2 0 00-1.999-2L16 3.002A5 5 0 0012 5a5 5 0 00-4-2H4a2 2 0 00-2 2v12a2 2 0 001.999 2H8a5 5 0 014 2 5 5 0 014-2z", {}, false},
};
// briefcase.svg
inline constexpr Element kBriefcase[] = {
    {Kind::Path, "M16 20V4a2 2 0 0 0-2-2h-4a2 2 0 0 0-2 2v16", {}, false},
    {Kind::Rect, nullptr, {2.0f, 6.0f, 20.0f, 14.0f, 2.0f}, false},
};
// graduation-cap.svg
inline constexpr Element kGraduationCap[] = {
    {Kind::Path, "M21.42 10.922a1 1 0 0 0-.019-1.838L12.83 5.18a2 2 0 0 0-1.66 0L2.6 9.08a1 1 0 0 0 0 1.832l8.57 3.908a2 2 0 0 0 1.66 0z", {}, false},
    {Kind::Path, "M22 10v6", {}, false},
    {Kind::Path, "M6 12.5V16a6 3 0 0 0 12 0v-3.5", {}, false},
};
// car.svg
inline constexpr Element kCar[] = {
    {Kind::Path, "M19 17h2c.6 0 1-.4 1-1v-3c0-.9-.7-1.7-1.5-1.9C18.7 10.6 16 10 16 10s-1.3-1.4-2.2-2.3c-.5-.4-1.1-.7-1.8-.7H5c-.6 0-1.1.4-1.4.9l-1.4 2.9A3.7 3.7 0 0 0 2 12v4c0 .6.4 1 1 1h2", {}, false},
    {Kind::Circle, nullptr, {7.0f, 17.0f, 2.0f}, false},
    {Kind::Path, "M9 17h6", {}, false},
    {Kind::Circle, nullptr, {17.0f, 17.0f, 2.0f}, false},
};
// tree-palm.svg
inline constexpr Element kTreePalm[] = {
    {Kind::Path, "M13 8c0-2.76-2.46-5-5.5-5S2 5.24 2 8h2l1-1 1 1h4", {}, false},
    {Kind::Path, "M13 7.14A5.82 5.82 0 0 1 16.5 6c3.04 0 5.5 2.24 5.5 5h-3l-1-1-1 1h-3", {}, false},
    {Kind::Path, "M5.89 9.71c-2.15 2.15-2.3 5.47-.35 7.43l4.24-4.25.7-.7.71-.71 2.12-2.12c-1.95-1.96-5.27-1.8-7.42.35", {}, false},
    {Kind::Path, "M11 15.5c.5 2.5-.17 4.5-1 6.5h4c2-5.5-.5-12-1-14", {}, false},
};
// tent.svg
inline constexpr Element kTent[] = {
    {Kind::Path, "M3.5 21 14 3", {}, false},
    {Kind::Path, "M20.5 21 10 3", {}, false},
    {Kind::Path, "M15.5 21 12 15l-3.5 6", {}, false},
    {Kind::Path, "M2 21h20", {}, false},
};
// sprout.svg
inline constexpr Element kSprout[] = {
    {Kind::Path, "M14 9.536V7a4 4 0 0 1 4-4h1.5a.5.5 0 0 1 .5.5V5a4 4 0 0 1-4 4 4 4 0 0 0-4 4c0 2 1 3 1 5a5 5 0 0 1-1 3", {}, false},
    {Kind::Path, "M4 9a5 5 0 0 1 8 4 5 5 0 0 1-8-4", {}, false},
    {Kind::Path, "M5 21h14", {}, false},
};
// fish.svg
inline constexpr Element kFish[] = {
    {Kind::Path, "M6.5 12c.94-3.46 4.94-6 8.5-6 3.56 0 6.06 2.54 7 6-.94 3.47-3.44 6-7 6s-7.56-2.53-8.5-6Z", {}, false},
    {Kind::Path, "M18 12v.5", {}, false},
    {Kind::Path, "M16 17.93a9.77 9.77 0 0 1 0-11.86", {}, false},
    {Kind::Path, "M7 10.67C7 8 5.58 5.97 2.73 5.5c-1 1.5-1 5 .23 6.5-1.24 1.5-1.24 5-.23 6.5C5.58 18.03 7 16 7 13.33", {}, false},
    {Kind::Path, "M10.46 7.26C10.2 5.88 9.17 4.24 8 3h5.8a2 2 0 0 1 1.98 1.67l.23 1.4", {}, false},
    {Kind::Path, "m16.01 17.93-.23 1.4A2 2 0 0 1 13.8 21H9.5a5.96 5.96 0 0 0 1.49-3.98", {}, false},
};
// paw-print.svg
inline constexpr Element kPawPrint[] = {
    {Kind::Circle, nullptr, {11.0f, 4.0f, 2.0f}, false},
    {Kind::Circle, nullptr, {18.0f, 8.0f, 2.0f}, false},
    {Kind::Circle, nullptr, {20.0f, 16.0f, 2.0f}, false},
    {Kind::Path, "M9 10a5 5 0 0 1 5 5v3.5a3.5 3.5 0 0 1-6.84 1.045Q6.52 17.48 4.46 16.84A3.5 3.5 0 0 1 5.5 10Z", {}, false},
};
// gift.svg
inline constexpr Element kGift[] = {
    {Kind::Path, "M12 7v14", {}, false},
    {Kind::Path, "M20 11v8a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2v-8", {}, false},
    {Kind::Path, "M7.5 7a1 1 0 0 1 0-5A4.8 8 0 0 1 12 7a4.8 8 0 0 1 4.5-5 1 1 0 0 1 0 5", {}, false},
    {Kind::Rect, nullptr, {3.0f, 7.0f, 18.0f, 4.0f, 1.0f}, false},
};
// party-popper.svg
inline constexpr Element kPartyPopper[] = {
    {Kind::Path, "M5.8 11.3 2 22l10.7-3.79", {}, false},
    {Kind::Path, "M4 3h.01", {}, false},
    {Kind::Path, "M22 8h.01", {}, false},
    {Kind::Path, "M15 2h.01", {}, false},
    {Kind::Path, "M22 20h.01", {}, false},
    {Kind::Path, "m22 2-2.24.75a2.9 2.9 0 0 0-1.96 3.12c.1.86-.57 1.63-1.45 1.63h-.38c-.86 0-1.6.6-1.76 1.44L14 10", {}, false},
    {Kind::Path, "m22 13-.82-.33c-.86-.34-1.82.2-1.98 1.11c-.11.7-.72 1.22-1.43 1.22H17", {}, false},
    {Kind::Path, "m11 2 .33.82c.34.86-.2 1.82-1.11 1.98C9.52 4.9 9 5.52 9 6.23V7", {}, false},
    {Kind::Path, "M11 13c1.93 1.93 2.83 4.17 2 5-.83.83-3.07-.07-5-2-1.93-1.93-2.83-4.17-2-5 .83-.83 3.07.07 5 2Z", {}, false},
};
// crown.svg
inline constexpr Element kCrown[] = {
    {Kind::Path, "M11.562 3.266a.5.5 0 0 1 .876 0L15.39 8.87a1 1 0 0 0 1.516.294L21.183 5.5a.5.5 0 0 1 .798.519l-2.834 10.246a1 1 0 0 1-.956.734H5.81a1 1 0 0 1-.957-.734L2.02 6.02a.5.5 0 0 1 .798-.519l4.276 3.664a1 1 0 0 0 1.516-.294z", {}, false},
    {Kind::Path, "M5 21h14", {}, false},
};
// sunset.svg
inline constexpr Element kSunset[] = {
    {Kind::Path, "M12 10V2", {}, false},
    {Kind::Path, "m4.93 10.93 1.41 1.41", {}, false},
    {Kind::Path, "M2 18h2", {}, false},
    {Kind::Path, "M20 18h2", {}, false},
    {Kind::Path, "m19.07 10.93-1.41 1.41", {}, false},
    {Kind::Path, "M22 22H2", {}, false},
    {Kind::Path, "m16 6-4 4-4-4", {}, false},
    {Kind::Path, "M16 18a4 4 0 0 0-8 0", {}, false},
};
// cloud-rain.svg
inline constexpr Element kCloudRain[] = {
    {Kind::Path, "M4 14.899A7 7 0 1 1 15.71 8h1.79a4.5 4.5 0 0 1 2.5 8.242", {}, false},
    {Kind::Path, "M16 14v6", {}, false},
    {Kind::Path, "M8 14v6", {}, false},
    {Kind::Path, "M12 16v6", {}, false},
};
// wand-sparkles.svg
inline constexpr Element kWandSparkles[] = {
    {Kind::Path, "m21.64 3.64-1.28-1.28a1.21 1.21 0 0 0-1.72 0L2.36 18.64a1.21 1.21 0 0 0 0 1.72l1.28 1.28a1.2 1.2 0 0 0 1.72 0L21.64 5.36a1.2 1.2 0 0 0 0-1.72", {}, false},
    {Kind::Path, "m14 7 3 3", {}, false},
    {Kind::Path, "M5 6v4", {}, false},
    {Kind::Path, "M19 14v4", {}, false},
    {Kind::Path, "M10 2v2", {}, false},
    {Kind::Path, "M7 8H3", {}, false},
    {Kind::Path, "M21 16h-4", {}, false},
    {Kind::Path, "M11 3H9", {}, false},
};

// panel-left-close
inline constexpr Element kPanelLeftClose[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 18.0f, 18.0f, 2.0f}, false},
    {Kind::Path, "M9 3v18", {}, false},
    {Kind::Path, "m16 15-3-3 3-3", {}, false},
};
// panel-left-open
inline constexpr Element kPanelLeftOpen[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 18.0f, 18.0f, 2.0f}, false},
    {Kind::Path, "M9 3v18", {}, false},
    {Kind::Path, "m14 9 3 3-3 3", {}, false},
};

inline constexpr Element kEllipsis[] = {
    {Kind::Circle,nullptr,{12,12,1},false}, {Kind::Circle,nullptr,{19,12,1},false}, {Kind::Circle,nullptr,{5,12,1},false},
};
// chevron-up.svg
inline constexpr Element kChevronUp[] = {{Kind::Path, "m18 15-6-6-6 6", {}, false}};
// flask-conical.svg
// power.svg (Lucide, ISC)
inline constexpr Element kPower[] = {
    {Kind::Path, "M12 2v10", {}, false},
    {Kind::Path, "M18.4 6.6a9 9 0 1 1-12.77.04", {}, false},
};
// folder-open.svg
inline constexpr Element kFolderOpen[] = {
    {Kind::Path, "m6 14 1.5-2.9A2 2 0 0 1 9.24 10H20a2 2 0 0 1 1.94 2.5l-1.54 6a2 2 0 0 1-1.95 1.5H4a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h3.9a2 2 0 0 1 1.69.9l.81 1.2a2 2 0 0 0 1.67.9H18a2 2 0 0 1 2 2v2", {}, false},
};
inline constexpr Element kFlaskConical[] = {
    {Kind::Path, "M14 2v6a2 2 0 0 0 .245.96l5.51 10.08A2 2 0 0 1 18 22H6a2 2 0 0 1-1.755-2.96l5.51-10.08A2 2 0 0 0 10 8V2", {}, false},
    {Kind::Path, "M6.453 15h11.094", {}, false},
    {Kind::Path, "M8.5 2h7", {}, false},
};
// video.svg (Lucide, ISC)
inline constexpr Element kVideo[] = {
    {Kind::Path, "m16 13 5.223 3.482a.5.5 0 0 0 .777-.416V7.87a.5.5 0 0 0-.752-.432L16 10.5", {}, false},
    {Kind::Rect, nullptr, {2.0f, 6.0f, 14.0f, 12.0f, 2.0f}, false},
};
// swatch-book.svg (Lucide, ISC)
inline constexpr Element kSwatchBook[] = {
    {Kind::Path, "M11 17a4 4 0 0 1-8 0V5a2 2 0 0 1 2-2h4a2 2 0 0 1 2 2Z", {}, false},
    {Kind::Path, "M16.7 13H19a2 2 0 0 1 2 2v4a2 2 0 0 1-2 2H7", {}, false},
    {Kind::Path, "M 7 17h.01", {}, false},
    {Kind::Path, "m11 8 2.3-2.3a2.4 2.4 0 0 1 3.404.004L18.6 7.6a2.4 2.4 0 0 1 .026 3.434L9.9 19.8", {}, false},
};
// settings-2.svg (Lucide, ISC)
inline constexpr Element kSettings2[] = {
    {Kind::Path, "M14 17H5", {}, false},
    {Kind::Path, "M19 7h-9", {}, false},
    {Kind::Circle, nullptr, {17.0f, 17.0f, 3.0f}, false},
    {Kind::Circle, nullptr, {7.0f, 7.0f, 3.0f}, false},
};
// plus.svg (Lucide, ISC)
inline constexpr Element kPlus[] = {{Kind::Path, "M5 12h14", {}, false}, {Kind::Path, "M12 5v14", {}, false}};
// minus.svg (Lucide, ISC)
inline constexpr Element kMinus[] = {{Kind::Path, "M5 12h14", {}, false}};
// refresh-cw.svg (Lucide, ISC)
inline constexpr Element kRefreshCw[] = {
    {Kind::Path, "M3 12a9 9 0 0 1 9-9 9.75 9.75 0 0 1 6.74 2.74L21 8", {}, false},
    {Kind::Path, "M21 3v5h-5", {}, false},
    {Kind::Path, "M21 12a9 9 0 0 1-9 9 9.75 9.75 0 0 1-6.74-2.74L3 16", {}, false},
    {Kind::Path, "M8 16H3v5", {}, false},
};
// sun-dim.svg (Lucide, ISC)
inline constexpr Element kSunDim[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 4.0f}, false},
    {Kind::Path, "M12 4h.01", {}, false},
    {Kind::Path, "M20 12h.01", {}, false},
    {Kind::Path, "M12 20h.01", {}, false},
    {Kind::Path, "M4 12h.01", {}, false},
    {Kind::Path, "M17.657 6.343h.01", {}, false},
    {Kind::Path, "M17.657 17.657h.01", {}, false},
    {Kind::Path, "M6.343 17.657h.01", {}, false},
    {Kind::Path, "M6.343 6.343h.01", {}, false},
};
// person-standing.svg (Lucide, ISC)
inline constexpr Element kPersonStanding[] = {
    {Kind::Circle, nullptr, {12.0f, 5.0f, 1.0f}, false},
    {Kind::Path, "m9 20 3-6 3 6", {}, false},
    {Kind::Path, "m6 8 6 2 6-2", {}, false},
    {Kind::Path, "M12 10v4", {}, false},
};
// send.svg (Lucide, ISC)
inline constexpr Element kSend[] = {
    {Kind::Path, "M14.536 21.686a.5.5 0 0 0 .937-.024l6.5-19a.496.496 0 0 0-.635-.635l-19 6.5a.5.5 0 0 0-.024.937l7.93 3.18a2 2 0 0 1 1.112 1.11z", {}, false},
    {Kind::Path, "m21.854 2.147-10.94 10.939", {}, false},
};
// package.svg (Lucide, ISC)
inline constexpr Element kPackage[] = {
    {Kind::Path, "M11 21.73a2 2 0 0 0 2 0l7-4A2 2 0 0 0 21 16V8a2 2 0 0 0-1-1.73l-7-4a2 2 0 0 0-2 0l-7 4A2 2 0 0 0 3 8v8a2 2 0 0 0 1 1.73z", {}, false},
    {Kind::Path, "M12 22V12", {}, false},
    {Kind::Path, "M3.29 7 12 12 20.71 7", {}, false},
    {Kind::Path, "m7.5 4.27 9 5.15", {}, false},
};
// library.svg (Lucide, ISC)
inline constexpr Element kLibrary[] = {
    {Kind::Path, "m16 6 4 14", {}, false},
    {Kind::Path, "M12 6v14", {}, false},
    {Kind::Path, "M8 8v12", {}, false},
    {Kind::Path, "M4 4v16", {}, false},
};
// grip-vertical.svg (Lucide, ISC)
inline constexpr Element kGripVertical[] = {
    {Kind::Circle, nullptr, {9.0f, 12.0f, 1.0f}, false}, {Kind::Circle, nullptr, {9.0f, 5.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {9.0f, 19.0f, 1.0f}, false}, {Kind::Circle, nullptr, {15.0f, 12.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {15.0f, 5.0f, 1.0f}, false}, {Kind::Circle, nullptr, {15.0f, 19.0f, 1.0f}, false},
};

// pencil.svg
inline constexpr Element kPencil[] = {
    {Kind::Path, "M21.174 6.812a1 1 0 0 0-3.986-3.987L3.842 16.174a2 2 0 0 0-.5.83l-1.321 4.352a.5.5 0 0 0 .623.622l4.353-1.32a2 2 0 0 0 .83-.497z", {}, false},
    {Kind::Path, "m15 5 4 4", {}, false},
};

// cloud-sun.svg (Lucide, ISC)
inline constexpr Element kCloudSun[] = {
    {Kind::Path, "M12 2v2", {}, false},
    {Kind::Path, "m4.93 4.93 1.41 1.41", {}, false},
    {Kind::Path, "M20 12h2", {}, false},
    {Kind::Path, "m19.07 4.93-1.41 1.41", {}, false},
    {Kind::Path, "M15.947 12.65a4 4 0 0 0-5.925-4.128", {}, false},
    {Kind::Path, "M13 22H7a5 5 0 1 1 4.9-6H13a3 3 0 0 1 0 6Z", {}, false},
};

// arrow-right.svg (Lucide, ISC)
inline constexpr Element kArrowRight[] = {
    {Kind::Path, "M5 12h14", {}, false},
    {Kind::Path, "m12 5 7 7-7 7", {}, false},
};

// sun-moon.svg (Lucide, ISC)
inline constexpr Element kSunMoon[] = {
    {Kind::Path, "M12 8a2.83 2.83 0 0 0 4 4 4 4 0 1 1-4-4", {}, false},
    {Kind::Path, "M12 2v2", {}, false},
    {Kind::Path, "M12 20v2", {}, false},
    {Kind::Path, "m4.9 4.9 1.4 1.4", {}, false},
    {Kind::Path, "m17.7 17.7 1.4 1.4", {}, false},
    {Kind::Path, "M2 12h2", {}, false},
    {Kind::Path, "M20 12h2", {}, false},
    {Kind::Path, "m6.3 17.7-1.4 1.4", {}, false},
    {Kind::Path, "m19.1 4.9-1.4 1.4", {}, false},
};

// pipette.svg (Lucide, ISC)
inline constexpr Element kPipette[] = {
    {Kind::Path, "m2 22 1-1h3l9-9", {}, false},
    {Kind::Path, "M3 21v-3l9-9", {}, false},
    {Kind::Path, "m15 6 3.4-3.4a2.1 2.1 0 1 1 3 3L18 9l.4.4a2.1 2.1 0 1 1-3 3l-3.8-3.8a2.1 2.1 0 1 1 3-3l.4.4Z", {}, false},
};

// waves.svg (Lucide, ISC)
inline constexpr Element kWaves[] = {
    {Kind::Path, "M2 6c.6.5 1.2 1 2.5 1C7 7 7 5 9.5 5c2.6 0 2.4 2 5 2 2.5 0 2.5-2 5-2 1.3 0 1.9.5 2.5 1", {}, false},
    {Kind::Path, "M2 12c.6.5 1.2 1 2.5 1 2.5 0 2.5-2 5-2 2.6 0 2.4 2 5 2 2.5 0 2.5-2 5-2 1.3 0 1.9.5 2.5 1", {}, false},
    {Kind::Path, "M2 18c.6.5 1.2 1 2.5 1 2.5 0 2.5-2 5-2 2.6 0 2.4 2 5 2 2.5 0 2.5-2 5-2 1.3 0 1.9.5 2.5 1", {}, false},
};
// list-filter.svg
inline constexpr Element kListFilter[] = {
    {Kind::Path, "M3 6h18", {}, false},
    {Kind::Path, "M7 12h10", {}, false},
    {Kind::Path, "M10 18h4", {}, false},
};
// clock.svg
inline constexpr Element kClock[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Path, "M12 6v6l4 2", {}, false},
};
// globe.svg
inline constexpr Element kGlobe[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Path, "M12 2a14.5 14.5 0 0 0 0 20 14.5 14.5 0 0 0 0-20", {}, false},
    {Kind::Path, "M2 12h20", {}, false},
};
// circle-question-mark.svg
inline constexpr Element kCircleHelp[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Path, "M9.09 9a3 3 0 0 1 5.83 1c0 2-3 3-3 3", {}, false},
    {Kind::Path, "M12 17h.01", {}, false},
};
// share-2.svg
inline constexpr Element kShare2[] = {
    {Kind::Circle, nullptr, {18.0f, 5.0f, 3.0f}, false},
    {Kind::Circle, nullptr, {6.0f, 12.0f, 3.0f}, false},
    {Kind::Circle, nullptr, {18.0f, 19.0f, 3.0f}, false},
    {Kind::Path, "M8.59 13.51l6.83 3.98", {}, false},
    {Kind::Path, "M15.41 6.51l-6.82 3.98", {}, false},
};
// file-text.svg
inline constexpr Element kFileText[] = {
    {Kind::Path, "M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7Z", {}, false},
    {Kind::Path, "M14 2v4a2 2 0 0 0 2 2h4", {}, false},
    {Kind::Path, "M10 9H8", {}, false},
    {Kind::Path, "M16 13H8", {}, false},
    {Kind::Path, "M16 17H8", {}, false},
};
// file-code.svg
inline constexpr Element kFileCode[] = {
    {Kind::Path, "M10 12.5 8 15l2 2.5", {}, false},
    {Kind::Path, "m14 12.5 2 2.5-2 2.5", {}, false},
    {Kind::Path, "M14 2v4a2 2 0 0 0 2 2h4", {}, false},
    {Kind::Path, "M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7z", {}, false},
};
// droplets.svg
inline constexpr Element kDroplets[] = {
    {Kind::Path, "M7 16.3c2.2 0 4-1.83 4-4.05 0-1.16-.57-2.26-1.71-3.19S7.29 6.75 7 5.3c-.29 1.45-1.14 2.84-2.29 3.76S3 11.1 3 12.25c0 2.22 1.8 4.05 4 4.05z", {}, false},
    {Kind::Path, "M12.56 6.6A10.97 10.97 0 0 0 14 3.02c.5 2.5 2 4.9 4 6.5s3 3.5 3 5.5a6.98 6.98 0 0 1-11.91 4.97", {}, false},
};
// triangle.svg
inline constexpr Element kTriangle[] = {
    {Kind::Path, "M13.73 4a2 2 0 0 0-3.46 0l-8 14A2 2 0 0 0 4 21h16a2 2 0 0 0 1.73-3Z", {}, false},
};
// circle-dot.svg
inline constexpr Element kCircleDot[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Circle, nullptr, {12.0f, 12.0f, 1.0f}, false},
};
// vibrate.svg
inline constexpr Element kVibrate[] = {
    {Kind::Path, "m2 8 2 2-2 2 2 2-2 2", {}, false},
    {Kind::Path, "m22 8-2 2 2 2-2 2 2 2", {}, false},
    {Kind::Rect, nullptr, {8.0f, 5.0f, 8.0f, 14.0f, 1.0f}, false},
};
// sparkle.svg
inline constexpr Element kSparkle[] = {
    {Kind::Path, "M9.937 15.5A2 2 0 0 0 8.5 14.063l-6.135-1.582a.5.5 0 0 1 0-.962L8.5 9.936A2 2 0 0 0 9.937 8.5l1.582-6.135a.5.5 0 0 1 .963 0L14.063 8.5A2 2 0 0 0 15.5 9.937l6.135 1.581a.5.5 0 0 1 0 .964L15.5 14.063a2 2 0 0 0-1.437 1.437l-1.582 6.135a.5.5 0 0 1-.963 0z", {}, false},
};
// haze.svg
inline constexpr Element kHaze[] = {
    {Kind::Path, "m5.2 6.2 1.4 1.4", {}, false},
    {Kind::Path, "M2 13h2", {}, false},
    {Kind::Path, "M20 13h2", {}, false},
    {Kind::Path, "m17.4 7.6 1.4-1.4", {}, false},
    {Kind::Path, "M22 17H2", {}, false},
    {Kind::Path, "M22 21H2", {}, false},
    {Kind::Path, "M16 13a4 4 0 0 0-8 0", {}, false},
    {Kind::Path, "M12 5V2.5", {}, false},
};
// circle.svg
inline constexpr Element kCircle[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
};
// timer.svg
inline constexpr Element kTimer[] = {
    {Kind::Path, "M10 2L14 2", {}, false},
    {Kind::Path, "M12 14L15 11", {}, false},
    {Kind::Circle, nullptr, {12.0f, 14.0f, 8.0f}, false},
};
// wind.svg
inline constexpr Element kWind[] = {
    {Kind::Path, "M12.8 19.6A2 2 0 1 0 14 16H2", {}, false},
    {Kind::Path, "M17.5 8a2.5 2.5 0 1 1 2 4H2", {}, false},
    {Kind::Path, "M9.8 4.4A2 2 0 1 1 11 8H2", {}, false},
};
// ruler.svg
inline constexpr Element kRuler[] = {
    {Kind::Path, "M21.3 15.3a2.4 2.4 0 0 1 0 3.4l-2.6 2.6a2.4 2.4 0 0 1-3.4 0L2.7 8.7a2.41 2.41 0 0 1 0-3.4l2.6-2.6a2.41 2.41 0 0 1 3.4 0Z", {}, false},
    {Kind::Path, "m14.5 12.5 2-2", {}, false},
    {Kind::Path, "m11.5 9.5 2-2", {}, false},
    {Kind::Path, "m8.5 6.5 2-2", {}, false},
    {Kind::Path, "m17.5 15.5 2-2", {}, false},
};
// focus.svg
inline constexpr Element kFocus[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 3.0f}, false},
    {Kind::Path, "M3 7V5a2 2 0 0 1 2-2h2", {}, false},
    {Kind::Path, "M17 3h2a2 2 0 0 1 2 2v2", {}, false},
    {Kind::Path, "M21 17v2a2 2 0 0 1-2 2h-2", {}, false},
    {Kind::Path, "M7 21H5a2 2 0 0 1-2-2v-2", {}, false},
};
// file-image.svg
inline constexpr Element kFileImage[] = {
    {Kind::Path, "M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7Z", {}, false},
    {Kind::Path, "M14 2v4a2 2 0 0 0 2 2h4", {}, false},
    {Kind::Circle, nullptr, {10.0f, 12.0f, 2.0f}, false},
    {Kind::Path, "m20 17-1.296-1.296a2.41 2.41 0 0 0-3.408 0L9 22", {}, false},
};
// hard-drive.svg
inline constexpr Element kHardDrive[] = {
    {Kind::Path, "M22 12L2 12", {}, false},
    {Kind::Path, "M5.45 5.11 2 12v6a2 2 0 0 0 2 2h16a2 2 0 0 0 2-2v-6l-3.45-6.89A2 2 0 0 0 16.76 4H7.24a2 2 0 0 0-1.79 1.11z", {}, false},
    {Kind::Path, "M6 16L6.01 16", {}, false},
    {Kind::Path, "M10 16L10.01 16", {}, false},
};
// cpu.svg
inline constexpr Element kCpu[] = {
    {Kind::Rect, nullptr, {4.0f, 4.0f, 16.0f, 16.0f, 2.0f}, false},
    {Kind::Rect, nullptr, {9.0f, 9.0f, 6.0f, 6.0f, 1.0f}, false},
    {Kind::Path, "M15 2v2", {}, false},
    {Kind::Path, "M15 20v2", {}, false},
    {Kind::Path, "M2 15h2", {}, false},
    {Kind::Path, "M2 9h2", {}, false},
    {Kind::Path, "M20 15h2", {}, false},
    {Kind::Path, "M20 9h2", {}, false},
    {Kind::Path, "M9 2v2", {}, false},
    {Kind::Path, "M9 20v2", {}, false},
};
// zap.svg
inline constexpr Element kZap[] = {
    {Kind::Path, "M4 14a1 1 0 0 1-.78-1.63l9.9-10.2a.5.5 0 0 1 .86.46l-1.92 6.02A1 1 0 0 0 13 10h7a1 1 0 0 1 .78 1.63l-9.9 10.2a.5.5 0 0 1-.86-.46l1.92-6.02A1 1 0 0 0 11 14z", {}, false},
};
// volume-2.svg
inline constexpr Element kVolume2[] = {
    {Kind::Path, "M11 4.702a.705.705 0 0 0-1.203-.498L6.413 7.587A1.4 1.4 0 0 1 5.416 8H3a1 1 0 0 0-1 1v6a1 1 0 0 0 1 1h2.416a1.4 1.4 0 0 1 .997.413l3.383 3.384A.705.705 0 0 0 11 19.298z", {}, false},
    {Kind::Path, "M16 9a5 5 0 0 1 0 6", {}, false},
    {Kind::Path, "M19.364 18.364a9 9 0 0 0 0-12.728", {}, false},
};
// languages.svg
inline constexpr Element kLanguages[] = {
    {Kind::Path, "m5 8 6 6", {}, false},
    {Kind::Path, "m4 14 6-6 2-3", {}, false},
    {Kind::Path, "M2 5h12", {}, false},
    {Kind::Path, "M7 2h1", {}, false},
    {Kind::Path, "m22 22-5-10-5 10", {}, false},
    {Kind::Path, "M14 18h6", {}, false},
};
// door-open.svg
inline constexpr Element kDoorOpen[] = {
    {Kind::Path, "M13 4h3a2 2 0 0 1 2 2v14", {}, false},
    {Kind::Path, "M2 20h3", {}, false},
    {Kind::Path, "M13 20h9", {}, false},
    {Kind::Path, "M10 12v.01", {}, false},
    {Kind::Path, "M13 4.562v16.157a1 1 0 0 1-1.242.97L5 20V5.562a2 2 0 0 1 1.515-1.94l4-1A2 2 0 0 1 13 4.561Z", {}, false},
};
// brick-wall.svg
inline constexpr Element kBrickWall[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 18.0f, 18.0f, 2.0f}, false},
    {Kind::Path, "M12 9v6", {}, false},
    {Kind::Path, "M16 15v6", {}, false},
    {Kind::Path, "M16 3v6", {}, false},
    {Kind::Path, "M3 15h18", {}, false},
    {Kind::Path, "M3 9h18", {}, false},
    {Kind::Path, "M8 15v6", {}, false},
    {Kind::Path, "M8 3v6", {}, false},
};
// lamp-wall-up.svg
inline constexpr Element kLampWallUp[] = {
    {Kind::Path, "M11 4h6l3 7H8l3-7Z", {}, false},
    {Kind::Path, "M14 11v5a2 2 0 0 1-2 2H8", {}, false},
    {Kind::Path, "M4 15h2a2 2 0 0 1 2 2v2a2 2 0 0 1-2 2H4v-6Z", {}, false},
};
// footprints.svg
inline constexpr Element kFootprints[] = {
    {Kind::Path, "M4 16v-2.38C4 11.5 2.97 10.5 3 8c.03-2.72 1.49-6 4.5-6C9.37 2 10 3.8 10 5.5c0 3.11-2 5.66-2 8.68V16a2 2 0 1 1-4 0Z", {}, false},
    {Kind::Path, "M20 20v-2.38c0-2.12 1.03-3.12 1-5.62-.03-2.72-1.49-6-4.5-6C14.63 6 14 7.8 14 9.5c0 3.11 2 5.66 2 8.68V20a2 2 0 1 0 4 0Z", {}, false},
    {Kind::Path, "M16 17h4", {}, false},
    {Kind::Path, "M4 13h4", {}, false},
};
// tree-deciduous.svg
inline constexpr Element kTreeDeciduous[] = {
    {Kind::Path, "M8 19a4 4 0 0 1-2.24-7.32A3.5 3.5 0 0 1 9 6.03V6a3 3 0 1 1 6 0v.04a3.5 3.5 0 0 1 3.24 5.65A4 4 0 0 1 16 19Z", {}, false},
    {Kind::Path, "M12 19v3", {}, false},
};
// eye-off.svg
inline constexpr Element kEyeOff[] = {
    {Kind::Path, "M10.733 5.076a10.744 10.744 0 0 1 11.205 6.575 1 1 0 0 1 0 .696 10.747 10.747 0 0 1-1.444 2.49", {}, false},
    {Kind::Path, "M14.084 14.158a3 3 0 0 1-4.242-4.242", {}, false},
    {Kind::Path, "M17.479 17.499a10.75 10.75 0 0 1-15.417-5.151 1 1 0 0 1 0-.696 10.75 10.75 0 0 1 4.446-5.143", {}, false},
    {Kind::Path, "m2 2 20 20", {}, false},
};
// mouse-pointer-2.svg
inline constexpr Element kMousePointer2[] = {
    {Kind::Path, "M4.037 4.688a.495.495 0 0 1 .651-.651l16 6.5a.5.5 0 0 1-.063.947l-6.124 1.58a2 2 0 0 0-1.438 1.435l-1.579 6.126a.5.5 0 0 1-.947.063z", {}, false},
};
// circle-play.svg
inline constexpr Element kCirclePlay[] = {
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
    {Kind::Path, "M10 8L16 12L10 16L10 8Z", {}, false},
};
// map.svg
inline constexpr Element kMap[] = {
    {Kind::Path, "M14.106 5.553a2 2 0 0 0 1.788 0l3.659-1.83A1 1 0 0 1 21 4.619v12.764a1 1 0 0 1-.553.894l-4.553 2.277a2 2 0 0 1-1.788 0l-4.212-2.106a2 2 0 0 0-1.788 0l-3.659 1.83A1 1 0 0 1 3 19.381V6.618a1 1 0 0 1 .553-.894l4.553-2.277a2 2 0 0 1 1.788 0z", {}, false},
    {Kind::Path, "M15 5.764v15", {}, false},
    {Kind::Path, "M9 3.236v15", {}, false},
};
// move-horizontal.svg
inline constexpr Element kMoveHorizontal[] = {
    {Kind::Path, "m18 8 4 4-4 4", {}, false},
    {Kind::Path, "M2 12h20", {}, false},
    {Kind::Path, "m6 8-4 4 4 4", {}, false},
};
// move-vertical.svg
inline constexpr Element kMoveVertical[] = {
    {Kind::Path, "M12 2v20", {}, false},
    {Kind::Path, "m8 18 4 4 4-4", {}, false},
    {Kind::Path, "m8 6 4-4 4 4", {}, false},
};
// ratio.svg
inline constexpr Element kRatio[] = {
    {Kind::Rect, nullptr, {6.0f, 2.0f, 12.0f, 20.0f, 2.0f}, false},
    {Kind::Rect, nullptr, {2.0f, 6.0f, 20.0f, 12.0f, 2.0f}, false},
};
// bot.svg
inline constexpr Element kBot[] = {
    {Kind::Path, "M12 8V4H8", {}, false},
    {Kind::Rect, nullptr, {4.0f, 8.0f, 16.0f, 12.0f, 2.0f}, false},
    {Kind::Path, "M2 14h2", {}, false},
    {Kind::Path, "M20 14h2", {}, false},
    {Kind::Path, "M15 13v2", {}, false},
    {Kind::Path, "M9 13v2", {}, false},
};
// scissors.svg
inline constexpr Element kScissors[] = {
    {Kind::Circle, nullptr, {6.0f, 6.0f, 3.0f}, false},
    {Kind::Path, "M8.12 8.12 12 12", {}, false},
    {Kind::Path, "M20 4 8.12 15.88", {}, false},
    {Kind::Circle, nullptr, {6.0f, 18.0f, 3.0f}, false},
    {Kind::Path, "M14.8 14.8 20 20", {}, false},
};
// archive.svg
inline constexpr Element kArchive[] = {
    {Kind::Rect, nullptr, {2.0f, 3.0f, 20.0f, 5.0f, 1.0f}, false},
    {Kind::Path, "M4 8v11a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8", {}, false},
    {Kind::Path, "M10 12h4", {}, false},
};
// file-search.svg
inline constexpr Element kFileSearch[] = {
    {Kind::Path, "M14 2v4a2 2 0 0 0 2 2h4", {}, false},
    {Kind::Path, "M4.268 21a2 2 0 0 0 1.727 1H18a2 2 0 0 0 2-2V7l-5-5H6a2 2 0 0 0-2 2v3", {}, false},
    {Kind::Path, "m9 18-1.5-1.5", {}, false},
    {Kind::Circle, nullptr, {5.0f, 14.0f, 3.0f}, false},
};
// memory-stick.svg
inline constexpr Element kMemoryStick[] = {
    {Kind::Path, "M6 19v-3", {}, false},
    {Kind::Path, "M10 19v-3", {}, false},
    {Kind::Path, "M14 19v-3", {}, false},
    {Kind::Path, "M18 19v-3", {}, false},
    {Kind::Path, "M8 11V9", {}, false},
    {Kind::Path, "M16 11V9", {}, false},
    {Kind::Path, "M12 11V9", {}, false},
    {Kind::Path, "M2 15h20", {}, false},
    {Kind::Path, "M2 7a2 2 0 0 1 2-2h16a2 2 0 0 1 2 2v1.1a2 2 0 0 0 0 3.837V17a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2v-5.1a2 2 0 0 0 0-3.837Z", {}, false},
};
// code.svg
inline constexpr Element kCode[] = {
    {Kind::Path, "M16 18L22 12L16 6", {}, false},
    {Kind::Path, "M8 6L2 12L8 18", {}, false},
};
// box.svg
inline constexpr Element kBox[] = {
    {Kind::Path, "M21 8a2 2 0 0 0-1-1.73l-7-4a2 2 0 0 0-2 0l-7 4A2 2 0 0 0 3 8v8a2 2 0 0 0 1 1.73l7 4a2 2 0 0 0 2 0l7-4A2 2 0 0 0 21 16Z", {}, false},
    {Kind::Path, "m3.3 7 8.7 5 8.7-5", {}, false},
    {Kind::Path, "M12 22V12", {}, false},
};
// image-down.svg
inline constexpr Element kImageDown[] = {
    {Kind::Path, "M10.3 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h14a2 2 0 0 1 2 2v10l-3.1-3.1a2 2 0 0 0-2.814.014L6 21", {}, false},
    {Kind::Path, "m14 19 3 3v-5.5", {}, false},
    {Kind::Path, "m17 22 3-3", {}, false},
    {Kind::Circle, nullptr, {9.0f, 9.0f, 2.0f}, false},
};
// snail.svg
inline constexpr Element kSnail[] = {
    {Kind::Path, "M2 13a6 6 0 1 0 12 0 4 4 0 1 0-8 0 2 2 0 0 0 4 0", {}, false},
    {Kind::Circle, nullptr, {10.0f, 13.0f, 8.0f}, false},
    {Kind::Path, "M2 21h12c4.4 0 8-3.6 8-8V7a2 2 0 1 0-4 0v6", {}, false},
    {Kind::Path, "M18 3 19.1 5.2", {}, false},
    {Kind::Path, "M22 3 20.9 5.2", {}, false},
};
// text.svg
inline constexpr Element kText[] = {
    {Kind::Path, "M17 6.1H3", {}, false},
    {Kind::Path, "M21 12.1H3", {}, false},
    {Kind::Path, "M15.1 18H3", {}, false},
};
// file-clock.svg
inline constexpr Element kFileClock[] = {
    {Kind::Path, "M16 22h2a2 2 0 0 0 2-2V7l-5-5H6a2 2 0 0 0-2 2v3", {}, false},
    {Kind::Path, "M14 2v4a2 2 0 0 0 2 2h4", {}, false},
    {Kind::Circle, nullptr, {8.0f, 16.0f, 6.0f}, false},
    {Kind::Path, "M9.5 17.5 8 16.25V14", {}, false},
};
// bell.svg
inline constexpr Element kBell[] = {
    {Kind::Path, "M10.268 21a2 2 0 0 0 3.464 0", {}, false},
    {Kind::Path, "M3.262 15.326A1 1 0 0 0 4 17h16a1 1 0 0 0 .74-1.673C19.41 13.956 18 12.499 18 8A6 6 0 0 0 6 8c0 4.499-1.411 5.956-2.738 7.326", {}, false},
};
// cloud-drizzle.svg
inline constexpr Element kCloudDrizzle[] = {
    {Kind::Path, "M4 14.899A7 7 0 1 1 15.71 8h1.79a4.5 4.5 0 0 1 2.5 8.242", {}, false},
    {Kind::Path, "M8 19v1", {}, false},
    {Kind::Path, "M8 14v1", {}, false},
    {Kind::Path, "M16 19v1", {}, false},
    {Kind::Path, "M16 14v1", {}, false},
    {Kind::Path, "M12 21v1", {}, false},
    {Kind::Path, "M12 16v1", {}, false},
};
// circle-power.svg
inline constexpr Element kCirclePower[] = {
    {Kind::Path, "M12 7v4", {}, false},
    {Kind::Path, "M7.998 9.003a5 5 0 1 0 8-.005", {}, false},
    {Kind::Circle, nullptr, {12.0f, 12.0f, 10.0f}, false},
};
// component.svg
inline constexpr Element kComponent[] = {
    {Kind::Path, "M15.536 11.293a1 1 0 0 0 0 1.414l2.376 2.377a1 1 0 0 0 1.414 0l2.377-2.377a1 1 0 0 0 0-1.414l-2.377-2.377a1 1 0 0 0-1.414 0z", {}, false},
    {Kind::Path, "M2.297 11.293a1 1 0 0 0 0 1.414l2.377 2.377a1 1 0 0 0 1.414 0l2.377-2.377a1 1 0 0 0 0-1.414L6.088 8.916a1 1 0 0 0-1.414 0z", {}, false},
    {Kind::Path, "M8.916 17.912a1 1 0 0 0 0 1.415l2.377 2.376a1 1 0 0 0 1.414 0l2.377-2.376a1 1 0 0 0 0-1.415l-2.377-2.376a1 1 0 0 0-1.414 0z", {}, false},
    {Kind::Path, "M8.916 4.674a1 1 0 0 0 0 1.414l2.377 2.376a1 1 0 0 0 1.414 0l2.377-2.376a1 1 0 0 0 0-1.414l-2.377-2.377a1 1 0 0 0-1.414 0z", {}, false},
};
// scan-search.svg
inline constexpr Element kScanSearch[] = {
    {Kind::Path, "M3 7V5a2 2 0 0 1 2-2h2", {}, false},
    {Kind::Path, "M17 3h2a2 2 0 0 1 2 2v2", {}, false},
    {Kind::Path, "M21 17v2a2 2 0 0 1-2 2h-2", {}, false},
    {Kind::Path, "M7 21H5a2 2 0 0 1-2-2v-2", {}, false},
    {Kind::Circle, nullptr, {12.0f, 12.0f, 3.0f}, false},
    {Kind::Path, "m16 16-1.9-1.9", {}, false},
};
// building-2.svg
inline constexpr Element kBuilding2[] = {
    {Kind::Path, "M6 22V4a2 2 0 0 1 2-2h8a2 2 0 0 1 2 2v18Z", {}, false},
    {Kind::Path, "M6 12H4a2 2 0 0 0-2 2v6a2 2 0 0 0 2 2h2", {}, false},
    {Kind::Path, "M18 9h2a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2h-2", {}, false},
    {Kind::Path, "M10 6h4", {}, false},
    {Kind::Path, "M10 10h4", {}, false},
    {Kind::Path, "M10 14h4", {}, false},
    {Kind::Path, "M10 18h4", {}, false},
};
// grid-3x3.svg
inline constexpr Element kGrid3x3[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 18.0f, 18.0f, 2.0f}, false},
    {Kind::Path, "M3 9h18", {}, false},
    {Kind::Path, "M3 15h18", {}, false},
    {Kind::Path, "M9 3v18", {}, false},
    {Kind::Path, "M15 3v18", {}, false},
};
// proportions.svg
inline constexpr Element kProportions[] = {
    {Kind::Rect, nullptr, {2.0f, 4.0f, 20.0f, 16.0f, 2.0f}, false},
    {Kind::Path, "M12 9v11", {}, false},
    {Kind::Path, "M2 9h13a2 2 0 0 1 2 2v9", {}, false},
};
// mic.svg
inline constexpr Element kMic[] = {
    {Kind::Path, "M12 2a3 3 0 0 0-3 3v7a3 3 0 0 0 6 0V5a3 3 0 0 0-3-3Z", {}, false},
    {Kind::Path, "M19 10v2a7 7 0 0 1-14 0v-2", {}, false},
    {Kind::Path, "M12 19L12 22", {}, false},
};
// folder.svg
inline constexpr Element kFolder[] = {
    {Kind::Path, "M20 20a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-7.9a2 2 0 0 1-1.69-.9L9.6 3.9A2 2 0 0 0 7.93 3H4a2 2 0 0 0-2 2v13a2 2 0 0 0 2 2Z", {}, false},
};
// radio.svg
inline constexpr Element kRadio[] = {
    {Kind::Path, "M4.9 19.1C1 15.2 1 8.8 4.9 4.9", {}, false},
    {Kind::Path, "M7.8 16.2c-2.3-2.3-2.3-6.1 0-8.5", {}, false},
    {Kind::Circle, nullptr, {12.0f, 12.0f, 2.0f}, false},
    {Kind::Path, "M16.2 7.8c2.3 2.3 2.3 6.1 0 8.5", {}, false},
    {Kind::Path, "M19.1 4.9C23 8.8 23 15.1 19.1 19", {}, false},
};
// tree-pine.svg
inline constexpr Element kTreePine[] = {
    {Kind::Path, "m17 14 3 3.3a1 1 0 0 1-.7 1.7H4.7a1 1 0 0 1-.7-1.7L7 14h-.3a1 1 0 0 1-.7-1.7L9 9h-.2A1 1 0 0 1 8 7.3L12 3l4 4.3a1 1 0 0 1-.8 1.7H15l3 3.3a1 1 0 0 1-.7 1.7H17Z", {}, false},
    {Kind::Path, "M12 22v-3", {}, false},
};
// film.svg
inline constexpr Element kFilm[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 18.0f, 18.0f, 2.0f}, false},
    {Kind::Path, "M7 3v18", {}, false},
    {Kind::Path, "M3 7.5h4", {}, false},
    {Kind::Path, "M3 12h18", {}, false},
    {Kind::Path, "M3 16.5h4", {}, false},
    {Kind::Path, "M17 3v18", {}, false},
    {Kind::Path, "M17 7.5h4", {}, false},
    {Kind::Path, "M17 16.5h4", {}, false},
};
// clapperboard.svg
inline constexpr Element kClapperboard[] = {
    {Kind::Path, "M20.2 6 3 11l-.9-2.4c-.3-1.1.3-2.2 1.3-2.5l13.5-4c1.1-.3 2.2.3 2.5 1.3Z", {}, false},
    {Kind::Path, "m6.2 5.3 3.1 3.9", {}, false},
    {Kind::Path, "m12.4 3.4 3.1 4", {}, false},
    {Kind::Path, "M3 11h18v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2Z", {}, false},
};
// book-image.svg
inline constexpr Element kBookImage[] = {
    {Kind::Path, "m20 13.7-2.1-2.1a2 2 0 0 0-2.8 0L9.7 17", {}, false},
    {Kind::Path, "M4 19.5v-15A2.5 2.5 0 0 1 6.5 2H19a1 1 0 0 1 1 1v18a1 1 0 0 1-1 1H6.5a1 1 0 0 1 0-5H20", {}, false},
    {Kind::Circle, nullptr, {10.0f, 8.0f, 2.0f}, false},
};
// paint-roller.svg
inline constexpr Element kPaintRoller[] = {
    {Kind::Rect, nullptr, {2.0f, 2.0f, 16.0f, 6.0f, 2.0f}, false},
    {Kind::Path, "M10 16v-2a2 2 0 0 1 2-2h8a2 2 0 0 0 2-2V7a2 2 0 0 0-2-2h-2", {}, false},
    {Kind::Rect, nullptr, {8.0f, 16.0f, 4.0f, 6.0f, 1.0f}, false},
};
// projector.svg
inline constexpr Element kProjector[] = {
    {Kind::Path, "M5 7 3 5", {}, false},
    {Kind::Path, "M9 6V3", {}, false},
    {Kind::Path, "m13 7 2-2", {}, false},
    {Kind::Circle, nullptr, {9.0f, 13.0f, 3.0f}, false},
    {Kind::Path, "M11.83 12H20a2 2 0 0 1 2 2v4a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2v-4a2 2 0 0 1 2-2h2.17", {}, false},
    {Kind::Path, "M16 16h2", {}, false},
};
// sliders-vertical.svg
inline constexpr Element kSlidersVertical[] = {
    {Kind::Path, "M4 21L4 14", {}, false},
    {Kind::Path, "M4 10L4 3", {}, false},
    {Kind::Path, "M12 21L12 12", {}, false},
    {Kind::Path, "M12 8L12 3", {}, false},
    {Kind::Path, "M20 21L20 16", {}, false},
    {Kind::Path, "M20 12L20 3", {}, false},
    {Kind::Path, "M2 14L6 14", {}, false},
    {Kind::Path, "M10 8L14 8", {}, false},
    {Kind::Path, "M18 16L22 16", {}, false},
};
// grip.svg
inline constexpr Element kGrip[] = {
    {Kind::Circle, nullptr, {12.0f, 5.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {19.0f, 5.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {5.0f, 5.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {12.0f, 12.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {19.0f, 12.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {5.0f, 12.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {12.0f, 19.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {19.0f, 19.0f, 1.0f}, false},
    {Kind::Circle, nullptr, {5.0f, 19.0f, 1.0f}, false},
};
// tv.svg
inline constexpr Element kTv[] = {
    {Kind::Rect, nullptr, {2.0f, 7.0f, 20.0f, 15.0f, 2.0f}, false},
    {Kind::Path, "M17 2L12 7L7 2", {}, false},
};
// chart-spline.svg
inline constexpr Element kChartSpline[] = {
    {Kind::Path, "M3 3v16a2 2 0 0 0 2 2h16", {}, false},
    {Kind::Path, "M7 16c.5-2 1.5-7 4-7 2 0 2 3 4 3 2.5 0 4.5-5 5-7", {}, false},
};
// frame.svg
inline constexpr Element kFrame[] = {
    {Kind::Path, "M22 6L2 6", {}, false},
    {Kind::Path, "M22 18L2 18", {}, false},
    {Kind::Path, "M6 2L6 22", {}, false},
    {Kind::Path, "M18 2L18 22", {}, false},
};
// rows-3.svg
inline constexpr Element kRows3[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 18.0f, 18.0f, 2.0f}, false},
    {Kind::Path, "M21 9H3", {}, false},
    {Kind::Path, "M21 15H3", {}, false},
};
// columns-3.svg
inline constexpr Element kColumns3[] = {
    {Kind::Rect, nullptr, {3.0f, 3.0f, 18.0f, 18.0f, 2.0f}, false},
    {Kind::Path, "M9 3v18", {}, false},
    {Kind::Path, "M15 3v18", {}, false},
};
// shield.svg
inline constexpr Element kShield[] = {
    {Kind::Path, "M20 13c0 5-3.5 7.5-7.66 8.95a1 1 0 0 1-.67-.01C7.5 20.5 4 18 4 13V6a1 1 0 0 1 1-1c2 0 4.5-1.2 6.24-2.72a1.17 1.17 0 0 1 1.52 0C14.51 3.81 17 5 19 5a1 1 0 0 1 1 1z", {}, false},
};
// move.svg
inline constexpr Element kMove[] = {
    {Kind::Path, "M12 2v20", {}, false},
    {Kind::Path, "m15 19-3 3-3-3", {}, false},
    {Kind::Path, "m19 9 3 3-3 3", {}, false},
    {Kind::Path, "M2 12h20", {}, false},
    {Kind::Path, "m5 9-3 3 3 3", {}, false},
    {Kind::Path, "m9 5 3-3 3 3", {}, false},
};
// scale.svg
inline constexpr Element kScale[] = {
    {Kind::Path, "m16 16 3-8 3 8c-.87.65-1.92 1-3 1s-2.13-.35-3-1Z", {}, false},
    {Kind::Path, "m2 16 3-8 3 8c-.87.65-1.92 1-3 1s-2.13-.35-3-1Z", {}, false},
    {Kind::Path, "M7 21h10", {}, false},
    {Kind::Path, "M12 3v18", {}, false},
    {Kind::Path, "M3 7h2c2 0 5-1 7-2 2 1 5 2 7 2h2", {}, false},
};
// copy.svg
inline constexpr Element kCopy[] = {
    {Kind::Rect, nullptr, {8.0f, 8.0f, 14.0f, 14.0f, 2.0f}, false},
    {Kind::Path, "M4 16c-1.1 0-2-.9-2-2V4c0-1.1.9-2 2-2h10c1.1 0 2 .9 2 2", {}, false},
};
// arrow-left.svg (Lucide, ISC)
inline constexpr Element kArrowLeft[] = {
    {Kind::Path, "m12 19-7-7 7-7", {}, false},
    {Kind::Path, "M19 12H5", {}, false},
};
// sunrise.svg (Lucide, ISC)
inline constexpr Element kSunrise[] = {
    {Kind::Path, "M12 2v8", {}, false},
    {Kind::Path, "m4.93 10.93 1.41 1.41", {}, false},
    {Kind::Path, "M2 18h2", {}, false},
    {Kind::Path, "M20 18h2", {}, false},
    {Kind::Path, "m19.07 10.93-1.41 1.41", {}, false},
    {Kind::Path, "M22 22H2", {}, false},
    {Kind::Path, "m8 6 4-4 4 4", {}, false},
    {Kind::Path, "M16 18a4 4 0 0 0-8 0", {}, false},
};
// hourglass.svg (Lucide, ISC)
inline constexpr Element kHourglass[] = {
    {Kind::Path, "M5 22h14", {}, false},
    {Kind::Path, "M5 2h14", {}, false},
    {Kind::Path, "M17 22v-4.172a2 2 0 0 0-.586-1.414L12 12l-4.414 4.414A2 2 0 0 0 7 17.828V22", {}, false},
    {Kind::Path, "M7 2v4.172a2 2 0 0 0 .586 1.414L12 12l4.414-4.414A2 2 0 0 0 17 6.172V2", {}, false},
};
// cloud-fog.svg (Lucide, ISC)
inline constexpr Element kCloudFog[] = {
    {Kind::Path, "M4 14.899A7 7 0 1 1 15.71 8h1.79a4.5 4.5 0 0 1 2.5 8.242", {}, false},
    {Kind::Path, "M16 17H7", {}, false},
    {Kind::Path, "M17 21H9", {}, false},
};

inline constexpr IconData kIcons[] = {
    {"activity", kActivity, static_cast<int>(sizeof(kActivity) / sizeof(kActivity[0]))},
    {"aperture", kAperture, static_cast<int>(sizeof(kAperture) / sizeof(kAperture[0]))},
    {"app-window", kAppWindow, static_cast<int>(sizeof(kAppWindow) / sizeof(kAppWindow[0]))},
    {"armchair", kArmchair, static_cast<int>(sizeof(kArmchair) / sizeof(kArmchair[0]))},
    {"blend", kBlend, static_cast<int>(sizeof(kBlend) / sizeof(kBlend[0]))},
    {"bug", kBug, static_cast<int>(sizeof(kBug) / sizeof(kBug[0]))},
    {"camera", kCamera, static_cast<int>(sizeof(kCamera) / sizeof(kCamera[0]))},
    {"chevron-down", kChevronDown, static_cast<int>(sizeof(kChevronDown) / sizeof(kChevronDown[0]))},
    {"chevron-right", kChevronRight, static_cast<int>(sizeof(kChevronRight) / sizeof(kChevronRight[0]))},
    {"circle-check", kCircleCheck, static_cast<int>(sizeof(kCircleCheck) / sizeof(kCircleCheck[0]))},
    {"circle-dashed", kCircleDashed, static_cast<int>(sizeof(kCircleDashed) / sizeof(kCircleDashed[0]))},
    {"columns-2", kColumns2, static_cast<int>(sizeof(kColumns2) / sizeof(kColumns2[0]))},
    {"contrast", kContrast, static_cast<int>(sizeof(kContrast) / sizeof(kContrast[0]))},
    {"crosshair", kCrosshair, static_cast<int>(sizeof(kCrosshair) / sizeof(kCrosshair[0]))},
    {"download", kDownload, static_cast<int>(sizeof(kDownload) / sizeof(kDownload[0]))},
    {"droplet", kDroplet, static_cast<int>(sizeof(kDroplet) / sizeof(kDroplet[0]))},
    {"external-link", kExternalLink, static_cast<int>(sizeof(kExternalLink) / sizeof(kExternalLink[0]))},
    {"fence", kFence, static_cast<int>(sizeof(kFence) / sizeof(kFence[0]))},
    {"heart", kHeart, static_cast<int>(sizeof(kHeart) / sizeof(kHeart[0]))},
    {"house", kHouse, static_cast<int>(sizeof(kHouse) / sizeof(kHouse[0]))},
    {"image", kImage, static_cast<int>(sizeof(kImage) / sizeof(kImage[0]))},
    {"info", kInfo, static_cast<int>(sizeof(kInfo) / sizeof(kInfo[0]))},
    {"keyboard", kKeyboard, static_cast<int>(sizeof(kKeyboard) / sizeof(kKeyboard[0]))},
    {"land-plot", kLandPlot, static_cast<int>(sizeof(kLandPlot) / sizeof(kLandPlot[0]))},
    {"layers", kLayers, static_cast<int>(sizeof(kLayers) / sizeof(kLayers[0]))},
    {"layout-dashboard", kLayoutDashboard, static_cast<int>(sizeof(kLayoutDashboard) / sizeof(kLayoutDashboard[0]))},
    {"lightbulb", kLightbulb, static_cast<int>(sizeof(kLightbulb) / sizeof(kLightbulb[0]))},
    {"list-checks", kListChecks, static_cast<int>(sizeof(kListChecks) / sizeof(kListChecks[0]))},
    {"maximize", kMaximize, static_cast<int>(sizeof(kMaximize) / sizeof(kMaximize[0]))},
    {"mirror-round", kMirrorRound, static_cast<int>(sizeof(kMirrorRound) / sizeof(kMirrorRound[0]))},
    {"monitor", kMonitor, static_cast<int>(sizeof(kMonitor) / sizeof(kMonitor[0]))},
    {"moon-star", kMoonStar, static_cast<int>(sizeof(kMoonStar) / sizeof(kMoonStar[0]))},
    {"moon", kMoon, static_cast<int>(sizeof(kMoon) / sizeof(kMoon[0]))},
    {"palette", kPalette, static_cast<int>(sizeof(kPalette) / sizeof(kPalette[0]))},
    {"puzzle", kPuzzle, static_cast<int>(sizeof(kPuzzle) / sizeof(kPuzzle[0]))},
    {"rotate-ccw", kRotateCcw, static_cast<int>(sizeof(kRotateCcw) / sizeof(kRotateCcw[0]))},
    {"save", kSave, static_cast<int>(sizeof(kSave) / sizeof(kSave[0]))},
    {"scan", kScan, static_cast<int>(sizeof(kScan) / sizeof(kScan[0]))},
    {"settings", kSettings, static_cast<int>(sizeof(kSettings) / sizeof(kSettings[0]))},
    {"sliders-horizontal", kSlidersHorizontal, static_cast<int>(sizeof(kSlidersHorizontal) / sizeof(kSlidersHorizontal[0]))},
    {"snowflake", kSnowflake, static_cast<int>(sizeof(kSnowflake) / sizeof(kSnowflake[0]))},
    {"sparkles", kSparkles, static_cast<int>(sizeof(kSparkles) / sizeof(kSparkles[0]))},
    {"spline", kSpline, static_cast<int>(sizeof(kSpline) / sizeof(kSpline[0]))},
    {"stethoscope", kStethoscope, static_cast<int>(sizeof(kStethoscope) / sizeof(kStethoscope[0]))},
    {"sun-medium", kSunMedium, static_cast<int>(sizeof(kSunMedium) / sizeof(kSunMedium[0]))},
    {"sun", kSun, static_cast<int>(sizeof(kSun) / sizeof(kSun[0]))},
    {"thermometer", kThermometer, static_cast<int>(sizeof(kThermometer) / sizeof(kThermometer[0]))},
    {"trees", kTrees, static_cast<int>(sizeof(kTrees) / sizeof(kTrees[0]))},
    {"triangle-alert", kTriangleAlert, static_cast<int>(sizeof(kTriangleAlert) / sizeof(kTriangleAlert[0]))},
    {"type", kType, static_cast<int>(sizeof(kType) / sizeof(kType[0]))},
    {"waves-horizontal", kWavesHorizontal, static_cast<int>(sizeof(kWavesHorizontal) / sizeof(kWavesHorizontal[0]))},
    {"wrench", kWrench, static_cast<int>(sizeof(kWrench) / sizeof(kWrench[0]))},
    {"x", kX, static_cast<int>(sizeof(kX) / sizeof(kX[0]))},
    {"search", kSearch, static_cast<int>(sizeof(kSearch) / sizeof(kSearch[0]))},
    {"undo-2", kUndo2, static_cast<int>(sizeof(kUndo2) / sizeof(kUndo2[0]))},
    {"chevron-left", kChevronLeft, static_cast<int>(sizeof(kChevronLeft) / sizeof(kChevronLeft[0]))},
    {"chevrons-left", kChevronsLeft, static_cast<int>(sizeof(kChevronsLeft) / sizeof(kChevronsLeft[0]))},
    {"chevrons-right", kChevronsRight, static_cast<int>(sizeof(kChevronsRight) / sizeof(kChevronsRight[0]))},
    {"check", kCheck, static_cast<int>(sizeof(kCheck) / sizeof(kCheck[0]))},
    {"gauge", kGauge, static_cast<int>(sizeof(kGauge) / sizeof(kGauge[0]))},
    {"eye", kEye, static_cast<int>(sizeof(kEye) / sizeof(kEye[0]))},
    {"bookmark", kBookmark, static_cast<int>(sizeof(kBookmark) / sizeof(kBookmark[0]))},
    {"trash-2", kTrash2, static_cast<int>(sizeof(kTrash2) / sizeof(kTrash2[0]))},
    {"user-round", kUserRound, static_cast<int>(sizeof(kUserRound) / sizeof(kUserRound[0]))},
    {"star", kStar, static_cast<int>(sizeof(kStar) / sizeof(kStar[0]))},
    {"coffee", kCoffee, static_cast<int>(sizeof(kCoffee) / sizeof(kCoffee[0]))},
    {"flower-2", kFlower2, static_cast<int>(sizeof(kFlower2) / sizeof(kFlower2[0]))},
    {"leaf", kLeaf, static_cast<int>(sizeof(kLeaf) / sizeof(kLeaf[0]))},
    {"flame", kFlame, static_cast<int>(sizeof(kFlame) / sizeof(kFlame[0]))},
    {"cloud", kCloud, static_cast<int>(sizeof(kCloud) / sizeof(kCloud[0]))},
    {"cloud-moon", kCloudMoon, static_cast<int>(sizeof(kCloudMoon) / sizeof(kCloudMoon[0]))},
    {"rainbow", kRainbow, static_cast<int>(sizeof(kRainbow) / sizeof(kRainbow[0]))},
    {"mountain", kMountain, static_cast<int>(sizeof(kMountain) / sizeof(kMountain[0]))},
    {"gem", kGem, static_cast<int>(sizeof(kGem) / sizeof(kGem[0]))},
    {"diamond", kDiamond, static_cast<int>(sizeof(kDiamond) / sizeof(kDiamond[0]))},
    {"music", kMusic, static_cast<int>(sizeof(kMusic) / sizeof(kMusic[0]))},
    {"headphones", kHeadphones, static_cast<int>(sizeof(kHeadphones) / sizeof(kHeadphones[0]))},
    {"gamepad-2", kGamepad2, static_cast<int>(sizeof(kGamepad2) / sizeof(kGamepad2[0]))},
    {"cat", kCat, static_cast<int>(sizeof(kCat) / sizeof(kCat[0]))},
    {"dog", kDog, static_cast<int>(sizeof(kDog) / sizeof(kDog[0]))},
    {"skull", kSkull, static_cast<int>(sizeof(kSkull) / sizeof(kSkull[0]))},
    {"rocket", kRocket, static_cast<int>(sizeof(kRocket) / sizeof(kRocket[0]))},
    {"bed", kBed, static_cast<int>(sizeof(kBed) / sizeof(kBed[0]))},
    {"bath", kBath, static_cast<int>(sizeof(kBath) / sizeof(kBath[0]))},
    {"sofa", kSofa, static_cast<int>(sizeof(kSofa) / sizeof(kSofa[0]))},
    {"lamp", kLamp, static_cast<int>(sizeof(kLamp) / sizeof(kLamp[0]))},
    {"lamp-desk", kLampDesk, static_cast<int>(sizeof(kLampDesk) / sizeof(kLampDesk[0]))},
    {"lamp-floor", kLampFloor, static_cast<int>(sizeof(kLampFloor) / sizeof(kLampFloor[0]))},
    {"lamp-ceiling", kLampCeiling, static_cast<int>(sizeof(kLampCeiling) / sizeof(kLampCeiling[0]))},
    {"baby", kBaby, static_cast<int>(sizeof(kBaby) / sizeof(kBaby[0]))},
    {"users", kUsers, static_cast<int>(sizeof(kUsers) / sizeof(kUsers[0]))},
    {"shirt", kShirt, static_cast<int>(sizeof(kShirt) / sizeof(kShirt[0]))},
    {"chef-hat", kChefHat, static_cast<int>(sizeof(kChefHat) / sizeof(kChefHat[0]))},
    {"utensils", kUtensils, static_cast<int>(sizeof(kUtensils) / sizeof(kUtensils[0]))},
    {"cake", kCake, static_cast<int>(sizeof(kCake) / sizeof(kCake[0]))},
    {"wine", kWine, static_cast<int>(sizeof(kWine) / sizeof(kWine[0]))},
    {"guitar", kGuitar, static_cast<int>(sizeof(kGuitar) / sizeof(kGuitar[0]))},
    {"book-open", kBookOpen, static_cast<int>(sizeof(kBookOpen) / sizeof(kBookOpen[0]))},
    {"briefcase", kBriefcase, static_cast<int>(sizeof(kBriefcase) / sizeof(kBriefcase[0]))},
    {"graduation-cap", kGraduationCap, static_cast<int>(sizeof(kGraduationCap) / sizeof(kGraduationCap[0]))},
    {"car", kCar, static_cast<int>(sizeof(kCar) / sizeof(kCar[0]))},
    {"tree-palm", kTreePalm, static_cast<int>(sizeof(kTreePalm) / sizeof(kTreePalm[0]))},
    {"tent", kTent, static_cast<int>(sizeof(kTent) / sizeof(kTent[0]))},
    {"sprout", kSprout, static_cast<int>(sizeof(kSprout) / sizeof(kSprout[0]))},
    {"fish", kFish, static_cast<int>(sizeof(kFish) / sizeof(kFish[0]))},
    {"paw-print", kPawPrint, static_cast<int>(sizeof(kPawPrint) / sizeof(kPawPrint[0]))},
    {"gift", kGift, static_cast<int>(sizeof(kGift) / sizeof(kGift[0]))},
    {"party-popper", kPartyPopper, static_cast<int>(sizeof(kPartyPopper) / sizeof(kPartyPopper[0]))},
    {"crown", kCrown, static_cast<int>(sizeof(kCrown) / sizeof(kCrown[0]))},
    {"sunset", kSunset, static_cast<int>(sizeof(kSunset) / sizeof(kSunset[0]))},
    {"cloud-rain", kCloudRain, static_cast<int>(sizeof(kCloudRain) / sizeof(kCloudRain[0]))},
    {"wand-sparkles", kWandSparkles, static_cast<int>(sizeof(kWandSparkles) / sizeof(kWandSparkles[0]))},
    {"panel-left-close", kPanelLeftClose, static_cast<int>(sizeof(kPanelLeftClose) / sizeof(kPanelLeftClose[0]))},
    {"panel-left-open", kPanelLeftOpen, static_cast<int>(sizeof(kPanelLeftOpen) / sizeof(kPanelLeftOpen[0]))},
    {"ellipsis",kEllipsis,static_cast<int>(sizeof(kEllipsis)/sizeof(kEllipsis[0]))},
    {"chevron-up",kChevronUp,static_cast<int>(sizeof(kChevronUp)/sizeof(kChevronUp[0]))},
    {"flask-conical", kFlaskConical, static_cast<int>(sizeof(kFlaskConical) / sizeof(kFlaskConical[0]))},
    {"folder-open", kFolderOpen, static_cast<int>(sizeof(kFolderOpen) / sizeof(kFolderOpen[0]))},
    {"power", kPower, static_cast<int>(sizeof(kPower) / sizeof(kPower[0]))},
    {"video", kVideo, static_cast<int>(sizeof(kVideo) / sizeof(kVideo[0]))},
    {"swatch-book", kSwatchBook, static_cast<int>(sizeof(kSwatchBook) / sizeof(kSwatchBook[0]))},
    {"settings-2", kSettings2, static_cast<int>(sizeof(kSettings2) / sizeof(kSettings2[0]))},
    {"plus", kPlus, static_cast<int>(sizeof(kPlus) / sizeof(kPlus[0]))},
    {"package", kPackage, static_cast<int>(sizeof(kPackage) / sizeof(kPackage[0]))},
    {"library", kLibrary, static_cast<int>(sizeof(kLibrary) / sizeof(kLibrary[0]))},
    {"grip-vertical", kGripVertical, static_cast<int>(sizeof(kGripVertical) / sizeof(kGripVertical[0]))},
    {"pencil", kPencil, static_cast<int>(sizeof(kPencil) / sizeof(kPencil[0]))},
    {"minus", kMinus, static_cast<int>(sizeof(kMinus) / sizeof(kMinus[0]))},
    {"refresh-cw", kRefreshCw, static_cast<int>(sizeof(kRefreshCw) / sizeof(kRefreshCw[0]))},
    {"send", kSend, static_cast<int>(sizeof(kSend) / sizeof(kSend[0]))},
    {"sun-dim", kSunDim, static_cast<int>(sizeof(kSunDim) / sizeof(kSunDim[0]))},
    {"person-standing", kPersonStanding, static_cast<int>(sizeof(kPersonStanding) / sizeof(kPersonStanding[0]))},
    {"cloud-sun", kCloudSun, static_cast<int>(sizeof(kCloudSun) / sizeof(kCloudSun[0]))},
    {"arrow-right", kArrowRight, static_cast<int>(sizeof(kArrowRight) / sizeof(kArrowRight[0]))},
    {"sun-moon", kSunMoon, static_cast<int>(sizeof(kSunMoon) / sizeof(kSunMoon[0]))},
    {"pipette", kPipette, static_cast<int>(sizeof(kPipette) / sizeof(kPipette[0]))},
    {"waves", kWaves, static_cast<int>(sizeof(kWaves) / sizeof(kWaves[0]))},
    {"list-filter", kListFilter, static_cast<int>(sizeof(kListFilter) / sizeof(kListFilter[0]))},
    {"clock", kClock, static_cast<int>(sizeof(kClock) / sizeof(kClock[0]))},
    {"copy", kCopy, static_cast<int>(sizeof(kCopy) / sizeof(kCopy[0]))},
    {"arrow-left", kArrowLeft, static_cast<int>(sizeof(kArrowLeft) / sizeof(kArrowLeft[0]))},
    {"cloud-fog", kCloudFog, static_cast<int>(sizeof(kCloudFog) / sizeof(kCloudFog[0]))},
    {"sunrise", kSunrise, static_cast<int>(sizeof(kSunrise) / sizeof(kSunrise[0]))},
    {"hourglass", kHourglass, static_cast<int>(sizeof(kHourglass) / sizeof(kHourglass[0]))},
    {"globe", kGlobe, static_cast<int>(sizeof(kGlobe) / sizeof(kGlobe[0]))},
    {"circle-question-mark", kCircleHelp, static_cast<int>(sizeof(kCircleHelp) / sizeof(kCircleHelp[0]))},
    {"share-2", kShare2, static_cast<int>(sizeof(kShare2) / sizeof(kShare2[0]))},
    {"file-text", kFileText, static_cast<int>(sizeof(kFileText) / sizeof(kFileText[0]))},
    {"file-code", kFileCode, static_cast<int>(sizeof(kFileCode) / sizeof(kFileCode[0]))},
    {"droplets", kDroplets, static_cast<int>(sizeof(kDroplets) / sizeof(kDroplets[0]))},
    {"triangle", kTriangle, static_cast<int>(sizeof(kTriangle) / sizeof(kTriangle[0]))},
    {"circle-dot", kCircleDot, static_cast<int>(sizeof(kCircleDot) / sizeof(kCircleDot[0]))},
    {"vibrate", kVibrate, static_cast<int>(sizeof(kVibrate) / sizeof(kVibrate[0]))},
    {"sparkle", kSparkle, static_cast<int>(sizeof(kSparkle) / sizeof(kSparkle[0]))},
    {"haze", kHaze, static_cast<int>(sizeof(kHaze) / sizeof(kHaze[0]))},
    {"circle", kCircle, static_cast<int>(sizeof(kCircle) / sizeof(kCircle[0]))},
    {"timer", kTimer, static_cast<int>(sizeof(kTimer) / sizeof(kTimer[0]))},
    {"wind", kWind, static_cast<int>(sizeof(kWind) / sizeof(kWind[0]))},
    {"ruler", kRuler, static_cast<int>(sizeof(kRuler) / sizeof(kRuler[0]))},
    {"focus", kFocus, static_cast<int>(sizeof(kFocus) / sizeof(kFocus[0]))},
    {"file-image", kFileImage, static_cast<int>(sizeof(kFileImage) / sizeof(kFileImage[0]))},
    {"hard-drive", kHardDrive, static_cast<int>(sizeof(kHardDrive) / sizeof(kHardDrive[0]))},
    {"cpu", kCpu, static_cast<int>(sizeof(kCpu) / sizeof(kCpu[0]))},
    {"zap", kZap, static_cast<int>(sizeof(kZap) / sizeof(kZap[0]))},
    {"volume-2", kVolume2, static_cast<int>(sizeof(kVolume2) / sizeof(kVolume2[0]))},
    {"languages", kLanguages, static_cast<int>(sizeof(kLanguages) / sizeof(kLanguages[0]))},
    {"door-open", kDoorOpen, static_cast<int>(sizeof(kDoorOpen) / sizeof(kDoorOpen[0]))},
    {"brick-wall", kBrickWall, static_cast<int>(sizeof(kBrickWall) / sizeof(kBrickWall[0]))},
    {"lamp-wall-up", kLampWallUp, static_cast<int>(sizeof(kLampWallUp) / sizeof(kLampWallUp[0]))},
    {"footprints", kFootprints, static_cast<int>(sizeof(kFootprints) / sizeof(kFootprints[0]))},
    {"tree-deciduous", kTreeDeciduous, static_cast<int>(sizeof(kTreeDeciduous) / sizeof(kTreeDeciduous[0]))},
    {"eye-off", kEyeOff, static_cast<int>(sizeof(kEyeOff) / sizeof(kEyeOff[0]))},
    {"mouse-pointer-2", kMousePointer2, static_cast<int>(sizeof(kMousePointer2) / sizeof(kMousePointer2[0]))},
    {"circle-play", kCirclePlay, static_cast<int>(sizeof(kCirclePlay) / sizeof(kCirclePlay[0]))},
    {"map", kMap, static_cast<int>(sizeof(kMap) / sizeof(kMap[0]))},
    {"move-horizontal", kMoveHorizontal, static_cast<int>(sizeof(kMoveHorizontal) / sizeof(kMoveHorizontal[0]))},
    {"move-vertical", kMoveVertical, static_cast<int>(sizeof(kMoveVertical) / sizeof(kMoveVertical[0]))},
    {"ratio", kRatio, static_cast<int>(sizeof(kRatio) / sizeof(kRatio[0]))},
    {"bot", kBot, static_cast<int>(sizeof(kBot) / sizeof(kBot[0]))},
    {"scissors", kScissors, static_cast<int>(sizeof(kScissors) / sizeof(kScissors[0]))},
    {"archive", kArchive, static_cast<int>(sizeof(kArchive) / sizeof(kArchive[0]))},
    {"file-search", kFileSearch, static_cast<int>(sizeof(kFileSearch) / sizeof(kFileSearch[0]))},
    {"memory-stick", kMemoryStick, static_cast<int>(sizeof(kMemoryStick) / sizeof(kMemoryStick[0]))},
    {"code", kCode, static_cast<int>(sizeof(kCode) / sizeof(kCode[0]))},
    {"box", kBox, static_cast<int>(sizeof(kBox) / sizeof(kBox[0]))},
    {"image-down", kImageDown, static_cast<int>(sizeof(kImageDown) / sizeof(kImageDown[0]))},
    {"snail", kSnail, static_cast<int>(sizeof(kSnail) / sizeof(kSnail[0]))},
    {"text", kText, static_cast<int>(sizeof(kText) / sizeof(kText[0]))},
    {"file-clock", kFileClock, static_cast<int>(sizeof(kFileClock) / sizeof(kFileClock[0]))},
    {"bell", kBell, static_cast<int>(sizeof(kBell) / sizeof(kBell[0]))},
    {"cloud-drizzle", kCloudDrizzle, static_cast<int>(sizeof(kCloudDrizzle) / sizeof(kCloudDrizzle[0]))},
    {"circle-power", kCirclePower, static_cast<int>(sizeof(kCirclePower) / sizeof(kCirclePower[0]))},
    {"component", kComponent, static_cast<int>(sizeof(kComponent) / sizeof(kComponent[0]))},
    {"scan-search", kScanSearch, static_cast<int>(sizeof(kScanSearch) / sizeof(kScanSearch[0]))},
    {"building-2", kBuilding2, static_cast<int>(sizeof(kBuilding2) / sizeof(kBuilding2[0]))},
    {"grid-3x3", kGrid3x3, static_cast<int>(sizeof(kGrid3x3) / sizeof(kGrid3x3[0]))},
    {"proportions", kProportions, static_cast<int>(sizeof(kProportions) / sizeof(kProportions[0]))},
    {"mic", kMic, static_cast<int>(sizeof(kMic) / sizeof(kMic[0]))},
    {"folder", kFolder, static_cast<int>(sizeof(kFolder) / sizeof(kFolder[0]))},
    {"radio", kRadio, static_cast<int>(sizeof(kRadio) / sizeof(kRadio[0]))},
    {"tree-pine", kTreePine, static_cast<int>(sizeof(kTreePine) / sizeof(kTreePine[0]))},
    {"film", kFilm, static_cast<int>(sizeof(kFilm) / sizeof(kFilm[0]))},
    {"clapperboard", kClapperboard, static_cast<int>(sizeof(kClapperboard) / sizeof(kClapperboard[0]))},
    {"book-image", kBookImage, static_cast<int>(sizeof(kBookImage) / sizeof(kBookImage[0]))},
    {"paint-roller", kPaintRoller, static_cast<int>(sizeof(kPaintRoller) / sizeof(kPaintRoller[0]))},
    {"projector", kProjector, static_cast<int>(sizeof(kProjector) / sizeof(kProjector[0]))},
    {"sliders-vertical", kSlidersVertical, static_cast<int>(sizeof(kSlidersVertical) / sizeof(kSlidersVertical[0]))},
    {"grip", kGrip, static_cast<int>(sizeof(kGrip) / sizeof(kGrip[0]))},
    {"tv", kTv, static_cast<int>(sizeof(kTv) / sizeof(kTv[0]))},
    {"chart-spline", kChartSpline, static_cast<int>(sizeof(kChartSpline) / sizeof(kChartSpline[0]))},
    {"frame", kFrame, static_cast<int>(sizeof(kFrame) / sizeof(kFrame[0]))},
    {"rows-3", kRows3, static_cast<int>(sizeof(kRows3) / sizeof(kRows3[0]))},
    {"columns-3", kColumns3, static_cast<int>(sizeof(kColumns3) / sizeof(kColumns3[0]))},
    {"shield", kShield, static_cast<int>(sizeof(kShield) / sizeof(kShield[0]))},
    {"move", kMove, static_cast<int>(sizeof(kMove) / sizeof(kMove[0]))},
    {"scale", kScale, static_cast<int>(sizeof(kScale) / sizeof(kScale[0]))},
};

} // namespace ApexUi::LucideData
