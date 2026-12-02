#pragma once
// Game fix for Apex Launcher's start of the EA app copy (docs/features/launcher/home-and-play.md, Start).
//
// Apex Launcher opens that copy through the EA app's link with the Sims 3 launcher's -editInGameMode:true, which makes the
// Sims 3 launcher start the game at once, and -apexDirect. The game asks for that switch through its "Services/Config"
// store (Steam 1.67.2: 0x0058B100, from five places: the world mode 0x00C5FE40 and four others), never through the
// process's command line alone: with the switch renamed there (edit_in_game_arg.h), players still got worlds in
// edit-in-game mode (no household, time stopped, map icons hidden). Each call that asks for "editInGameMode" is pointed
// at an answer of "no" instead, only when -apexDirect is on the command line, so Create a World's own edit-in-game start
// keeps it. The calls are found by the push of the name before them, so every build takes the same path.
// The scripts' CommandLine.FindSwitch reads the same store through a value lookup with the name given at run time; that
// call answers no for editInGameMode too, or the scripts block every game speed change (edit_mode_guard.cpp).
namespace EditModeGuard {

// Init thread, once the game's code is decrypted (after the first Present). apexDirect: -apexDirect was on the line.
void Install(bool apexDirect);

} // namespace EditModeGuard
