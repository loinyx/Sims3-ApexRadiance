#pragma once
// Crash report: an unhandled exception in the game process writes ApexRadiance_Crash.txt (exception, registers, the
// module + offset of the faulting address and of every stack value that points into a module's code, the arguments of
// the calls whose return addresses those are, the data the registers and those arguments point to, the Apex features
// that were on) and a small minidump ApexRadiance_Crash.dmp in the Apex Radiance folder, then passes the exception on
// (to the game's own filter, else Windows Error Reporting). Two files, overwritten by the next crash; the last ten
// sessions' are kept in Crashes\.
// The filter runs in a broken process: it uses no heap, only stack buffers and Win32 calls.
#include <string>

namespace CrashReport {

// Sets the unhandled-exception filter (keeps the previous one and calls it after writing the report). Call it once the
// game has started (after its own start-up code, which may set a filter too).
void Install();
// Sets Apex's terminate handler on the calling thread (MSVC keeps it per thread); first line of every Apex thread body
void ThreadStart();
// Takes the filter back when another module replaced it (that one then runs after the report); pump thread, every second
void Refresh();
// FreeLibrary only: removes the vectored handler (and the filter if still ours) before the image is unmapped
void Shutdown();
// The Apex features on right now (one line); the pump thread refreshes it, the report copies it
void SetFeatureLine(const std::string& line);
// A COM object the game passes to the device: null, or an aligned, readable pointer whose vtable is in a module's image
// with code as its first entry (vtables that passed once are remembered). False for freed memory filled with other data.
bool PlausibleObject(const void* object);
// Logs one that was not (kind, the pointer, its first words, the game's calls) and keeps it for the crash report; the
// first twelve, then one in a thousand. Changes nothing: the call goes on as before.
void NoteBadObject(const char* kind, const void* object, unsigned slot, const void* caller);
// Where another thread of the game is now, for a freeze: its EIP, then the return addresses on its stack nearest first, as
// "module+offset < module+offset ...". The thread is suspended only to read its registers and copy its stack (no heap,
// no lock meanwhile). Empty when it cannot be read; never the calling thread.
std::string ThreadStack(unsigned long threadId);

} // namespace CrashReport
