#pragma once
// Street lamps light nearby outdoor objects (fences, bushes, props) like they light the ground (see object_light_bridge.cpp).
#include <cstdint>
#include <string>
#include <vector>
namespace ObjectLightBridge {
bool Install(std::string& error);
void Uninstall();
void SetStrength(float s);
void SetAllObjects(bool on); // also railings, stairs, columns (objects whose script never enabled lamp light); new rigs only
void OnPresent();   // render thread, every frame
std::string Status();
// Stock pink lamp colour -> warm white (0 = game colour, 1 = warm white), for street lamps and lot lamps. Applies to
// lights created afterwards; RetintLamps re-colours the stock lamps already there.
// The colour thunks are shared: Night Lights (its tint) and Sky & Light (its lamp rows) each hold them; the game's code
// comes back when neither does. Night Lights' tint applies only while it holds them.
enum : unsigned { kColourNightLights = 1, kColourSkyLight = 2 };
bool InstallLampColour(unsigned holder);
void UninstallLampColour(unsigned holder);
void SetLampTint(float street, float lot);
// Sky & Light's Lamp light rows on every lamp's colour: warmth as per-channel factors (the luma kept), Lamp brightness and
// Street light glow (street lamps) as gains 0..2; window lights (7 / 8, daylight into rooms) keep the game's colour.
// (1, 1, 1), 1, 1 = nothing. Any thread; lights already there follow at the next RetintLamps.
void SetStyleLamps(const float warm[3], float gain, float glow);
// Sky & Light's Each lamp edits: the edit of the object a light belongs to (false: none). Colour replaces the stock pink
// (luminance matched; Night Lights' tint and the Lamp warmth row then leave it alone), brightness multiplies the written
// colour. Called from the colour thunks (inside the game's light code) and RetintLamps; null: no edits. Any thread.
struct LampTweak {
    bool hasColour = false;
    float colour[3] = {1.0f, 1.0f, 1.0f};
    float brightness = 1.0f;
};
using LampTweakFn = bool (*)(const void* light, LampTweak& out);
void SetLampTweaks(LampTweakFn fn);
// While `out` is set on this thread, every light the creation thunks colour is appended to it (the lights an attach made).
// Only while the colour thunks are installed (LampColourActive). Returns the collector it replaces (a nested attach).
std::vector<uintptr_t>* CollectCreated(std::vector<uintptr_t>* out);
bool LampColourActive();
// Re-colours the lamps among `lights` (the game's light enumeration) with the current tints and rows: a light still
// holding the colour this mod gave it from its game colour, any other from the colour it has now; their object rigs
// gather again. Render thread. Returns how many changed (and, with `recoloured`, which).
int RetintLamps(const std::vector<uintptr_t>& lights, std::vector<uintptr_t>* recoloured = nullptr);
// Object rigs gather their lights again at the next OnPresent (e.g. the moonlight changed)
void RequestRigRefresh();
bool RigRefreshPending(); // render thread: refresh request not yet dispatched
// The room-mode rigs of that room (id 0: room 0) gather again at the next OnPresent: a lamp edit taken without its room's
// solve (physical GPU room lamps). Any thread.
void RegatherRigsOfRoom(uintptr_t tracker, int story, int id);
// Gather thread (LevelLightShare's room gather, once the room's list is final): true, once, when a room-mode rig of that room
// gathered while the game had emptied its list (state 1, [NoLight] lights); the caller has its rigs gather again
bool TakeEmptyGatherRoom(const void* room);
std::string LampColourStatus();
// The room a room-mode rig gathered its lights for (its last gather; null when not seen). Any thread.
const void* RigRoom(uintptr_t rig);
// The rig of the part being drawn is a Sim's (drawn with a Sim skin pixel shader): Smooth lamp light on Sims takes it for
// 10 s. Render thread.
void NoteSimRig(uintptr_t rig);
// A rig's box in the world: its centre and half extents; false when the rig is not readable. Any thread.
bool RigBox(uintptr_t rig, float centre[3], float half[3]);
// (F7) the outdoor lamps a room-mode rig took through its room's openings at its last gather, with their share and whether
// the game kept them over its luminance cut; empty when none. Any thread.
std::string RigOpeningNote(uintptr_t rig);
}
