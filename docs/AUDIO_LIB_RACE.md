# The sound library's lock: a race in the game, closed in the port

One boot in roughly ten (headless, 64-bit host) the process died in the game's sound code: `FUN_00739130` reading `[0x8b7bb0] + 0x38` with
that global at zero (guest address 0x38, host fault at arena + 0x38), and, less often, another form further on (`FUN_00465600`). It looked like
a matter of the size of `FrontB`; it is not. This is what it is, what was measured and what was done.

## What the library is

The game's sound library (code 0x738e00..0x73c700, called "the library" below) keeps four contexts of 0x928 bytes at 0x8b5710, an
"initialised" byte at 0x8b7bbc and two words used as a lock and a cursor:

| word | meaning |
| --- | --- |
| `0x8b7bc0` | the lock: 0 free, -1 taken by an entry point, `[context + 0x30]` while a context is selected |
| `0x8b7bb0` | the current context (set by `0x73b620(index)`, read by everything that works on it, 0 outside a call) |

Every entry point (about twenty-three: 0x738e20, 0x738ef0, 0x739030, 0x739130, 0x739320, 0x739460, ... 0x73b160) starts the same way:

```
mov al, [0x8b7bbc]     ; initialised?
test al, al / je out
mov eax, [0x8b7bc0]    ; taken?
test eax, eax / jne busy       ; -> return -18 (0xffffffee)
push -1                ; take it
call 0x73b620          ;   mov eax,[lock]; test; jne L1; or eax,-1; mov [lock],eax   <- the store
test eax, eax / je busy
...                    ; work; each context: call 0x73b620(i) sets [0x8b7bb0] and [lock]
mov [0x8b7bc0], 0      ; leave: the lock, then
mov [0x8b7bb0], 0      ; the current context
```

That is a check (`cmp [lock], 0`) and a set (`mov [lock], -1`) of one word, two steps with the call in between. The protocol is "whoever finds the
word set returns busy", and it works as long as nobody is between the two steps when somebody else arrives.

## Who calls it

Two threads, found with a hardware write watchpoint on 0x8b7bb0 in every thread but the first (`tools/dbgwatch.cpp`, a debug-API launcher; no game
data in it) and the guest stack of the trapped thread:

* the **main thread**: the sound manager (0x45a000..0x483fb8), every frame and on events: `0x483b40` -> `0x482350` -> `0x4826d4` (a loop over the
  players) -> `0x739130`, `0x739030`, `0x739320`, ...;
* the **audio thread** (entry 0x7263c7, priority time-critical, one pass every 10 ms): `0x7263b6` (under the game's mutex `[0x8b47dc]`) ->
  `0x7260f7` (the DirectSound ring) -> `0x726275` -> `0x725cbe` -> **`0x73b90d`, the pump**, which does the same as an entry point but takes the
  lock with a plain `mov dword ptr [0x8b7bc0], 0xffffffff` (0x73b92e) after its own `cmp [lock], 0`, calls the stream service `0x46c130`, runs the four
  contexts (`0x73b620(i)`, `0x73b400`, `0x73b750`) and leaves with the two stores of zero. The watchpoint saw it 100 times a second, five stores each.

The audio thread holds the game's mutex while it is in the library; the sound manager functions read for this (`0x483b40`, `0x482350`, `0x4826d4`) take
none before they call it. The mutex would keep the two apart only if both took it.

## The race

Thread A passes `cmp [lock], 0`; thread B passes it too (or A is a few instructions short of the store); both store -1 and both are in the library.
The first to finish stores 0 in the lock and in the current context; the other, still inside, reads `[0x8b7bb0]` (0 now) and dereferences it. The
crash site in `FUN_00739130` is the read at 0x73927d (`mov edx, [eax + 0x38]`, eax = `[0x8b7bb0]` read at 0x739274), after the main thread had taken the
library and selected context 0.

On the hardware the game was made for (one core, the audio thread of time-critical priority preempting the main one at its timer) the window is
the distance between two adjacent instructions and a thread switch has to land in it. With two cores both threads really run at the same time
and the window is the time two of them take to arrive within ~20 ns of each other: with the main thread calling the library many times a
frame and the audio thread a hundred times a second, in about one boot in ten (below). (That is also why "set the CPU affinity of the game to one core" is the oldest advice
for random crashes of this game on modern PCs, and why the port's widescreen options have a `single_core_affinity`.) Nothing in the translation
makes it more likely than a 64-bit host with free cores does; the port is faithful to the game here, and the game is racy.

Why the size of `FrontB` changed how often: it moves when the main thread is busy calling the library (the loading phase) against the audio ticks;
it is a phase, not a cause.

## What is changed

The game's protocol is kept and the taking of the word becomes one atomic step (`audio_lib_claim.hpp`, `audio_lib_claim.cpp`, hooks in
`audio_lib_hooks.cpp`; two hooks of the translated code in `mods/platform_spec.json`):

| hook | where | what it does now |
| --- | --- | --- |
| `snd_lib_select` (function) | 0x73b620 | for the call that takes the library (`push -1; call`, or `or edi,-1; push edi; call`, recognised by the code bytes before the return address): compare-exchange of the word 0 -> -1; a thread that loses gets eax = 0, which every call site already answers with the busy exit that does not touch the lock. Every other call (a context index, 0..3): the game's code, instruction by instruction. |
| `snd_pump_take` (replace) | 0x73b92e..0x73b938 | the pump's store of -1 becomes the same compare-exchange; when it loses, the pump returns at once (its pushed registers dropped, as at its own busy exit 0x73b9a7). |

No wait, no lock, no sleep: a thread that finds the library taken gets what the game already gave it when it found it taken one instruction earlier.
`NFSU2_AUDIO_LIB_CLAIM=0` in the environment runs the game's own two-step lock instead (the comparison run).
`audio_lib_claim_tests` compares the function with a transcription of the game's instructions for every lock value, context set and index (3 855
checks) and runs six threads at the lock: with the compare-exchange never two are inside; with the game's check and a set, the same load puts two
or more inside a million times in a few seconds.

The platform logs the first three times a thread loses and the total at exit (`audio library: N time(s) a thread found the library taken after its own
check`): it is the number of times the game would have had two threads inside. A build whose pages predate the hooks says so at start and runs the
game's own code.

### Measured (headless 64-bit boot, four boots at a time on 16 cores, 70 s each, the repro of the console-hub session: the PC's `FrontB` with 17,920 bytes of zeros, no window)

| run | boots | ended by themselves | alive at 70 s |
| --- | --- | --- | --- |
| before (the integration build), hub folder | 20 | 2 (`SIGSEGV`, the form above) | 18 |
| **same build as the fix, `NFSU2_AUDIO_LIB_CLAIM=0`** (the game's own lock), hub folder | 28 | 9, all the form above | 19 |
| **fix**, hub folder | 104 | 1 (another crash, below) | 103 |
| **fix**, the PC's own files | 68 | 0 | 68 |

In 109 of the 172 boots with the fix at least one thread lost the race and was sent away as busy (206 lines in the logs, which keep the first twenty of each
boot: 158 at the call that takes the library, 48 in the pump). So the race is not rare: two threads are inside at once in most boots, and what ends
the process is the fraction of those in which the first one to leave clears the context the other is reading.

**The one boot that ended with the fix** stopped about three seconds after DirectSound was created, before the first audio bank was bound
(12 lines of output where the library's crashes have 23); none of the nine crashes with the lock off looks like that. It is a different failure: the
access violation at 0xAAAAAAAE in 0x465600 described under "Other failures looked at".

### What it does not do

* The leaving of the library stores the lock (0) and then the current context (0): a thread that took the lock between those two stores would have its
  context cleared. The stores are adjacent instructions, a thread has to be stopped between them for the whole of another's entry; it was not seen,
  and closing it means replacing about twenty-four pairs of stores. Not done.
* `0x73b2a0` (`mov [lock], -1` at 0x73b2a2, an administrative entry that is called at start and stop) is not changed.
* Only the 64-bit platform installs the hooks (`Platform64`, and its reference engine); the 32-bit pages were not regenerated or built.

## Other failures looked at

* **`fast64_boot`: "DIFFERENT after 57 imports"** (about one run in six). The comparison is of the sequence of imports of all threads; the audio thread
  starts to call DirectSound while the main thread is still importing, and which of the two reaches a given import first is up to the scheduler.
  That is a property of comparing two multi-threaded runs; it does not involve the library and this change does not touch it.
* **A stop at 0x465600** (the console-hub session's second form, the one that touch-screen saw at start). It is **not** the sound library and this change
  does not touch it. It was captured twice with the fix on (1 boot of 104 in the batch above, and 2 of 121 boots run under `tools/dbgwatch.cpp`, which prints the guest stack at the fault), each on the main thread, at 2.3 s and 8.5 s into the boot in the two captured under the tool,
  as an access violation at guest address 0xAAAAAAAE (`mov esi, [eax + 4]` at 0x46562b with `eax = [ebx + 0xc]` = 0xAAAAAAAA, the fill the game's
  allocator gives a new block). The guest stack of the main thread at the fault (the second capture; the first, before the tool printed it, showed the same address): `0x54c014` -> `0x6fea6d` -> `0x6fe7b8` -> ... -> `0x465546` -> `0x6f7740` ->
  `0x6f74a0` -> `0x6f7c4a` -> `0x6f8284` -> `0x6f753d` -> `0x6f7f82` -> `0x531e72` -> `0x6fed08` -> `0x6fe9c9` -> `0x6fe8c3` (a method at 0x6fe8a6 that passes
  its stream object, `[this + 0x30]`) -> `0x465600`.
  What the function does: it takes the object's `STRM` header (`[obj]`, tag at +0), reads the remaining size `[obj + 8]` and the current block `[obj + 0xc]`,
  dereferences the block (`[block + 4]`) and **only then** enters the critical section of the header (`0x6f55dd`, `EnterCriticalSection` on header + 4),
  to subtract from `[obj + 8]`. So the block pointer is read, and used, outside the lock that guards it, in the main thread, while another thread of the game
  (the loaders, or the audio thread) may be changing the object. It is the same family as the library's (the game reads shared state before it takes the
  lock that guards it, and it only shows with cores to run two threads at once) but it is another piece of code, in the game's stream/chunk container, and no
  lock word of the sound library is involved. It was not fixed here: that is a second change of the translated code (the read before the lock at 0x465627 would have
  to move after the call at 0x465641), with its own measurement. Where it shows: about 1 boot in 100 with the padded `FrontB`, 0 of 68 with the PC's files.

  **With eight boots at a time** (the console-hub session's method, which loads the CPU more): PC files alone, fix off 8 of 48 boots die; fix on 1 of 200;
  padded `FrontB`, fix on 1 of 200. The one with the PC files stopped late (after the banks were bound), the one with the padded `FrontB` early, and a capture under `tools/dbgwatch.cpp` (1 crash in 33 boots)
  of a boot with the PC files is again this function: the fault is at 0xAAAAAAAE, and the
  `STRM` object the registers hold (0x20a80080) has its tag written (`STRM`) and every other word still the allocator's fill, so it was being built, or had just been
  built, when the main thread read through it. A write watchpoint on that object's first two words, armed in every thread but the first, did not trap once in a
  normal boot: the other threads do not write it, so this does not look like a second thread building it under the main one. What is left is something on the main thread
  itself (the guest stack at the fault passes through the game's own call-backs, `0x531e72`, called from inside the `STRM` code) running at a moment that varies with timing.
  Not explained; kept for its own session.

  **Explained and closed (2026-12-22, `stream_queue.hpp`).** It was a second thread after all, on the two words the watchpoint did not cover. The container's
  queues (0x10 bytes each, made by `0x477500`) hold the bytes waiting at +8 and the chunk to read next at +0xc, and `0x477500` never initialises +0xc. The
  writer (`0x464fc0`) adds to +8 at 0x4650c7 and only then, when the queue was empty, stores +0xc at 0x4650d0. It is inside the critical section; the
  reader (`0x465600`) looks at both before it enters it. Between the two stores it sees bytes waiting and follows 0xAAAAAAAA (or, later in the queue's
  life, a chunk already given back). Moving the reader's load behind the lock would not be enough by itself for `0x47fc50`, which reads the pair the same way,
  so the fix is in the writer: the hook `stream_queue_add` (before 0x4650be) stores the chunk first when the queue is empty.
  `NFSU2_STREAM_QUEUE_ORDER=0` leaves the game's own order.
  A host whose loads can pass each other (aarch64) needs the readers in order too: load fences between the look at the count and the load of the chunk in
  `0x465600` (before 0x465627) and twice in `0x47fc50` (before 0x47fd65 and 0x47fe38). `0x465760` loads the chunk inside the critical section and
  `0x4656b0` / `0x4656f0` only look at the count. The fences do nothing on x64; they have not been run on an aarch64 host.
  Measured (x64, null renderer) with a test-only hook at 0x4650cc that sleeps between the two stores (not in the repository):

  | between the stores | the game's order | with the fix |
  | --- | --- | --- |
  | 20 ms | 3 of 3 boots stop | 0 of 3 |
  | 2 ms | 7 of 7 | 0 of 7 |
  | nothing, eight at a time | not run in this batch | 0 of 8 |

  Each boot was given 14 to 20 s. With 20 ms it stops right after the third audio bank is bound, where the user's launcher run of build 00ff45e stopped.

## Reproducing

`tools/dbgwatch.cpp` (`clang++ -O1 tools/dbgwatch.cpp -o dbgwatch.exe`) runs a program under the debug API and arms a write watchpoint on guest
addresses in every thread but the first; each trap writes the time, the thread, the host `rip` and the watched words, and the guest stack of
the trapped thread when `DBGWATCH_STACK_FIRST=n` / `DBGWATCH_STACK_EVERY=n` are set:

```
dbgwatch <log> <seconds> 8b7bb0,8b7bc0 -- speed_fast64.exe --boot64 <export> <game> 400000000000 all
```
