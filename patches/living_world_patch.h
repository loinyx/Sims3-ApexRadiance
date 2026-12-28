#pragma once
// The rows of Plants & Grass and Storms & Tornadoes, by the card they are in (their pages are in apex_gui.cpp)
class ApexPatch;
namespace LivingWorld {
void DrawPlantsGroup(ApexPatch* patch, int group); // 0 the plants, 1 the grass
void DrawStormsGroup(ApexPatch* patch, int group); // 0 the storms, 1 the tornadoes, 2 the damage, 3 what the storm script does
} // namespace LivingWorld
