#pragma once
// Frame pacing (tools/mods/pacing.py, mods/pacing_spec.json): the game waits for the end of each frame by reading
// QueryPerformanceCounter in a loop that does nothing else, which keeps one core busy for the whole wait. With a host wait installed
// the hook `frame_wait` waits the same time that way instead (sleeping most of it) and leaves the frame's time as the game's loop does.
#include <cstdint>
#include <string>

namespace nfsu2raw {
// `wait` blocks the calling thread for about `nanoseconds` (the host's precise sleep: an OS sleep for most of it, then a short spin).
// nullptr leaves the game's own loop. Returns a description for the log. Called before the translated entry point runs.
std::string install_frame_wait(void (*wait)(int64_t nanoseconds));
}
