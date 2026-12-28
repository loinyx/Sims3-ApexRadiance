#pragma once
// Plants & Grass and Storms & Tornadoes (docs/features/living-world.md): modelled plants and grass blades in place of the game's flat cards, and the
// weather that goes with them. The two features (patches/living_world_patch.cpp) share this module: the storms use the plants' trees and wind.
#include <string>

namespace LivingWorld {

inline constexpr const char* kPlantsName = "PlantsAndGrass"; // [patches.*] names: never renamed
inline constexpr const char* kStormsName = "StormsAndTornadoes";

// Read once a frame on the render thread, where the menu also writes them
struct PlantSettings {
    bool models = true;       // modelled plants; off: the game's own cards, held still
    int detail = 2;           // 0 low, 1 medium, 2 high
    float breeze = 1.0f;      // 0 still .. 3
    float fullDetail = 1.5f;  // how far off plants keep their full detail
    int layers = 3;           // crossed cards a clump, for plants without a model
    float lean = 1.1f;        // how far those cards lean up
    bool grass = true;        // blades on every lawn
    float grassHeight = 1.0f, grassDensity = 1.0f;
    bool grassShade = true;   // darker between the blades
    bool paths = true;        // grass is trodden down where Sims walk
    float pathTime = 1.0f;    // times how long it stays down
};
struct StormSettings {
    float wind = 1.0f;        // 0 none .. 2: what a storm does to plants and rain
    bool puddles = true;
    float leaves = 1.0f, branches = 1.0f; // flying leaves, broken branches: 0 none
    float branchMinutes = 1.0f;           // real minutes a branch lies after the rain
    bool tornado = true;
    float chance = 1.0f;      // in a hundred heavy rains
    float tornadoWind = 1.0f, tornadoSize = 1.0f, tornadoSpeed = 7.0f, debris = 1.0f;
    int days = 7;             // between two tornadoes, in the game's days
    float siren = 22.0f;      // seconds of warning
    bool houseDamage = true, fallenTrees = true;
    float litter = 1.0f;      // what lies on the ground after a tornado
    float volume = 1.0f;
    // what the game's script does (storm script package)
    bool lightning = true, powerCut = true, reactions = true, cameraShake = true, clearRain = true;
    int crewCost = 1500;
};
PlantSettings& Plants();
StormSettings& Storms();

// Both: any thread but not from inside a device call of this module. False: why, in English for the menu
bool SwitchPlants(bool on, std::string& why);
void SwitchStorms(bool on);

float GpuMs(); // the grass, ms a frame; < 0 not measured

// A tornado as soon as it rains hard, wherever its chance stands
enum class Call { None, Waiting, Here };
Call TornadoCall();
void CallTornado(bool on);
bool Damaged(); // fallen trees or torn roofs are kept in this game
void MendAll(); // all of it stands again at once

// The storm script: Sims' reactions, the cleanup crew and power cuts (Mods\Packages, read at the game's start)
enum class Script { NoFolder, Missing, Old, Ready, Running };
Script ScriptState();
bool InstallScript();

std::string DiagText();

} // namespace LivingWorld
