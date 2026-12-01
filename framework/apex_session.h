#pragma once
// The play session this process belongs to. Apex Launcher names it (APEX_SESSION, or -apexSession:<id> on the command line
// when the EA app starts the game and the environment does not reach it); a game started any other way gets a name of its
// own. The same name is in the log's header, the crash report, every capture and the launcher's own log and sessions.json,
// so a report ties them together without guessing by time.
#include <cstdint>
#include <string>

namespace ApexSession {

// "S-20261130-191602-AB12" from Apex Launcher, "G-20261130-191602-7F3C" for a game started without it. Never empty.
const std::string& Id();
// Apex Launcher named the session
bool FromLauncher();
// When the process started (UTC, as a FILETIME value), and how long it has run (ms)
uint64_t StartedFileTime();
uint64_t UptimeMs();
// "1 h 12 min", "4 min 05 s"
std::string Duration(uint64_t ms);
// The header block of the log: who started the game, the process, Windows and memory. Lines end in CRLF.
std::string LogHeader();

} // namespace ApexSession
