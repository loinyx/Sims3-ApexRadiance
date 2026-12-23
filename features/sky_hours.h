#pragma once
// The Hour & weather studio's edits (docs/features/sky-and-light.md "Hour & weather studio"): one part's colour curve in
// one weather, or in all four, as points the player adds, moves, recolours and removes. Every edit is a CurveEdit (the
// base keys Compile grades with the page rows); an untouched curve is only drawn, its first edit stores its points, and
// points equal to the style's leave no edit behind. Times are canonical curve hours (6 = sunrise, 18 = sunset); the
// menu draws them in clock hours with the live sun times. No windows.h or ImGui: tools/sky_light_test builds this file.
#include "sky_style.h"
#include <span>
#include <string>
#include <vector>

namespace SkyLight {

// The world's own keys of a slot, for a style without its own curve (sky_light.cpp sets it; empty: no world)
void SetHourWorld(GameCurve world);

// A part of the studio's list: the curve slots it edits (s[1] >= 0: a cloud part whose second layer follows by the
// same factor) under one of the groups Light, Sky, Clouds and Water
struct HourPart {
    const char* name;
    const char* help;
    int s[2];
    int group; // 0 Light, 1 Sky, 2 Clouds, 3 Water
};
std::span<const HourPart> StudioParts();
inline constexpr const char* kHourGroups[] = {"Lighting", "Sky", "Clouds", "Water"};
inline constexpr int kAnyWeather = 4; // the studio's "Any": an edit goes to all four weathers

// What an edit works on: the style and its saved edits, the weathers an edit writes, the weather drawn and the sun times
struct HourScope {
    std::string style;
    Edits saved;
    std::vector<int> edit{0}; // the weathers an edit goes to (Any: 0..3)
    int shown = 0;            // the weather drawn (Any: Clear's)
    float rise = 6.0f, set = 18.0f;
};
// The scope of one weather pick (0..3, or kAnyWeather)
HourScope MakeScope(std::string style, Edits saved, int weather, float rise = 6.0f, float set = 18.0f);

const CurveEdit* FindCurve(const Edits& e, int w, int s);
// A slot's keys under By hour: the style's own (a built-in's or a file's), else the world's (empty: no world)
std::vector<Key> StyleKeys(const std::string& style, int slot);
// The keys a slot has with these edits: their points, else the style's
std::vector<Key> HourBase(const Edits& e, const std::string& style, int w, int s);
// A curve's editable points: the player's, else the style's simplified (false: no curve, as with no world)
bool PointsOf(const Edits& e, const std::string& style, int w, int s, std::vector<Key>& pts, bool& wrap);
void ValueAt(const Edits& e, const std::string& style, int w, int s, float t, float out[3]);

std::string ClockText(float h);
// "18:24", "1824", "18.24", "18h24", "18" as clock hours (-1: not a time)
float ParseClock(const char* s);
float WrapHour(float t);
float HourGap(float a, float b); // (around midnight too)
float HourScale(const float* v);
float Luma(const float* v);
// The point within gap of t (-1: none)
int NearPoint(const std::vector<Key>& pts, float t, float gap = kPointGap);
// For each point of a, the point of b within gap (-1: none): NearPoint for each, in n log m (two curves compared)
std::vector<int> MatchPoints(const std::vector<Key>& a, const std::vector<Key>& b, float gap);

// Puts points into e; points equal to the style's leave no edit behind (the changed dots and Put back stay honest)
void StorePoints(Edits& e, const HourScope& x, int w, int s, std::vector<Key> pts, bool wrap);
// A slot's colour at t (curve time): the point there, else a new one (the curve keeps its picture around it)
bool SetAt(Edits& e, const HourScope& x, int w, int s, float t, const float rgb[3]);
// A slot back to the style at t: a style point gets the style's colour, an added one goes
void PutBackAt(Edits& e, const HourScope& x, int w, int s, float t);
bool CurveChanged(const Edits& a, const Edits& b, int w, int s);
// Moves the points at `from` (curve time) to the clock hour `hour`, each kept between its neighbours; the new time (of
// the weather drawn)
float MoveHour(Edits& e, const HourScope& x, std::span<const int> slots, float from, float hour);
// Removes the point at t; false when nothing went (a curve keeps at least two points)
bool RemoveHour(Edits& e, const HourScope& x, std::span<const int> slots, float t);
// Adds a point at t keeping each curve's look (no jump); false when every curve has one there already
bool KeepHour(Edits& e, const HourScope& x, std::span<const int> slots, float t);
// The point at t scaled by f in every weather of the scope (a black one set to grey)
void ScaleHour(Edits& e, const HourScope& x, std::span<const int> slots, float t, float f, float grey);
// A part's colour at t in every weather of the scope (reset: back to the style's); a cloud part's second layer follows
void SetPartAt(Edits& e, const HourScope& x, const HourPart& part, float t, const float rgb[3], bool reset);
// The slots' curves of these weathers back as saved
void PutBackSlots(Edits& e, const Edits& saved, std::span<const int> slots, std::span<const int> weathers);
// Every curve back as saved (Put back everything by hour)
void PutBackAllHours(Edits& e, const Edits& saved);
// One weather's curves of these slots copied over the weathers in `to` (each to its own points)
void CopyWeather(Edits& e, const HourScope& x, int from, const bool to[4], std::span<const int> slots);
// One weather's colours in [lo, hi) (curve time, its points and lo itself) set in the weathers in `to`
void CopyMoment(Edits& e, const HourScope& x, int from, const bool to[4], std::span<const int> slots, float lo, float hi);
// The list of points under the graph: the points whose clock hour (or a day away) is in [h0, h1], in time order
struct PointRow {
    size_t i;    // the point's index in pts
    float clock; // its clock hour within [h0, h1]
};
bool ClockInView(float h0, float h1, float clock, float& out);
std::vector<PointRow> PointRows(const std::vector<Key>& pts, float rise, float set, float h0, float h1);
// The point picked once the one at t (curve time) is removed: the next one in the day, else the one before (-1: none)
float NeighbourOf(const std::vector<Key>& pts, float rise, float set, float t);
// Where "+ Add a point" goes: the middle of the largest gap between the clock hours in [h0, h1] (sorted or not)
float LargestGap(std::vector<float> clocks, float h0, float h1);
// The slot's points the player changed from the style's, over every weather (distinct hours)
int ChangedHours(const Edits& e, const Edits& saved, const std::string& style, int slot);
// Parts of the studio's list with any curve off the style's (for the hub's line)
int ChangedParts(const Edits& e, const Edits& saved);
bool PartChanged(const Edits& e, const Edits& saved, const HourPart& part, int weather); // weather kAnyWeather: any

// A change made by item `id` (0: none, a key or a menu) pressed at `start` belongs to the step of the last change (item
// lastId pressed at lastStart): the same press (a drag), or a second press of a double-click (a row's double-click Reset)
inline bool SameGesture(unsigned id, double start, unsigned lastId, double lastStart, double doubleClick) {
    return id != 0 && id == lastId && start - lastStart > -0.05 && start - lastStart < doubleClick;
}

// Undo and redo of one value (the studio's style state): Push the state before a change, Undo / Redo swap it with the
// current one. At most kMax steps are kept
template <class T> class History {
public:
    static constexpr size_t kMax = 100;
    // Where a gesture started: its depth and the redo steps then (a drag put back gets both back)
    struct Mark {
        size_t depth = 0;
        std::vector<T> redo;
    };
    void Push(T before) {
        undo_.push_back(std::move(before));
        if (undo_.size() > kMax) undo_.erase(undo_.begin()), dropped_++;
        redo_.clear();
    }
    bool Undo(T& cur) { return Swap(undo_, redo_, cur); }
    bool Redo(T& cur) { return Swap(redo_, undo_, cur); }
    Mark Here() const { return {Depth(), redo_}; }
    // Forgets the steps past the mark and brings its redo steps back (a gesture put back as if it never happened)
    void PutBack(Mark m) {
        while (Depth() > m.depth && !undo_.empty()) undo_.pop_back();
        redo_ = std::move(m.redo);
    }
    // The steps taken, the ones dropped past kMax counted too: a depth read before a change still names the state before
    // it once the history is full
    size_t Depth() const { return dropped_ + undo_.size(); }
    size_t Kept() const { return undo_.size(); }
    bool CanUndo() const { return !undo_.empty(); }
    bool CanRedo() const { return !redo_.empty(); }
    // Every kept state, undo and redo (a style file renamed or gone: its steps follow it)
    template <class F> void Each(F f) {
        for (T& t : undo_) f(t);
        for (T& t : redo_) f(t);
    }

private:
    static bool Swap(std::vector<T>& from, std::vector<T>& to, T& cur) {
        if (from.empty()) return false;
        to.push_back(std::move(cur));
        cur = std::move(from.back());
        from.pop_back();
        return true;
    }
    std::vector<T> undo_, redo_;
    size_t dropped_ = 0;
};

} // namespace SkyLight
