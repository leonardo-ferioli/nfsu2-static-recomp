#pragma once
// The game's stream container ("STRM", FUN_00477500: the intro movies' and other streamed files' chunks) hands chunks from the loader's
// thread to the reader's through queues of 0x10 bytes: +0 the container, +4 the queue's number, +8 the bytes waiting, +0xc the chunk to
// read next. The writer (FUN_00464fc0) adds to +8 (0x4650c7) and only then, when the queue was empty, stores +0xc (0x4650d0). It does both
// inside the container's critical section, but the reader (FUN_00465600) looks at +8 and follows +0xc before it enters it. Between the two
// stores it finds bytes waiting and no chunk: +0xc is never initialised, so the first time it is the allocator's fill (0xAAAAAAAA) and the
// process ends reading 0xAAAAAAAE; later on it is a chunk already given back. FUN_0047fc50 reads the two the same way.
// (docs/AUDIO_LIB_RACE.md, "A stop at 0x465600".)
//
// The fix: the chunk is stored before the count when the queue is empty. The game then stores the same value again. Nothing else changes: an
// empty queue's +0xc has no reader, and the writer holds the critical section.
//
// Two hooks of the translated code (mods/platform_spec.json): "stream_queue_add", before 0x4650be (the load of the count), and
// "stream_queue_read", before 0x465627 (the reader, past its look at the count), a load fence for hosts whose loads can pass each other
// (aarch64). The reference engine reaches both through `run_reference`.
#include <cstdint>

namespace nfsu2raw {
struct Cpu;
namespace stream_queue {

constexpr uint32_t kAdd = 0x4650beu;     // eax = the queue, [esp + 0x14] = the chunk; the count is about to be loaded, added to and stored
constexpr uint32_t kRead = 0x465627u;    // the reader has seen bytes waiting and is about to load the chunk
constexpr uint32_t kCount = 8u, kChunk = 0xcu;

// Installs / removes the hooks. NFSU2_STREAM_QUEUE_ORDER=0 leaves the game's own order (the comparison run). Pages generated before the
// hooks existed run the game's own code, and the log says so.
void attach();
void detach();
void run_reference(Cpu& c);              // the reference engine, before it runs the instruction at c.pc

}  // namespace stream_queue
}  // namespace nfsu2raw
