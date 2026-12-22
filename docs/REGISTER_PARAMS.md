# Guest registers in host registers (the code shape of the fast backend)

This is the code shape `tools/generate_fast.py` produces by default (`--reg-params x86:3`). The older shape, one function per 4 KiB
page, stays available as `--reg-params off` (the differential trace build and a few diagnostic options use it); the numbers below
compare the two.

## Why

Profiling a race (17-23 fps at 2496x1664) showed ~65% of main-thread time in translated code. In the default shape every guest
instruction loads and stores its registers through `Cpu::regs`, every branch block updates `c.instructions` and every back edge
`c.chain` in memory, and the flag bytes are stored after each flag-setting instruction because the 4 KiB-page function has
~1000 entry points (one per instruction) that defeat register allocation and scalar promotion.

## Shape

`tools/gen_regs.py` cuts the program into guest superblocks, one C++ function each, instead of one function per page:

* A function starts at a *leader* (static branch/call target, call return site, function entry, jump-table destination, any
  32-bit word of the image that points into the code, the first instruction after an unconditional transfer, a gap or a page
  boundary) and runs to the next leader. Conditional branches leave by tail call; the fall-through continues inline.
* The *K hottest* general registers travel as arguments (`x86:K`: ESP EAX ECX ESI EDI EDX EBX EBP in that order, clang `regcall`;
  `x64`: all eight, clang `preserve_none`) and are handed on by `[[clang::musttail]]` calls. Registers that are not arguments stay
  in `Cpu::regs`, but `Cpu&` is `__restrict`, so inside a function (and a self loop) the compiler keeps them in host registers.
* Flags are function locals, stored to `Cpu::regs` only where whole-program liveness (`flaglive.py`) says a successor reads them.
* The executed-instruction count is a down-counter in a register (`bud`), checked on backward edges and dynamic transfers; it
  replaces `c.chain`. `c.instructions` is exact at every runtime service, hook and exit (instruction counts equal the default
  shape in `fast_dynamic_boot` and the JDLZ/hash benchmarks).
* Dynamic transfers (RETURN, CALLIND, BRANCHIND) store `c.pc` and enter `ent_dispatch` (switch on page, then on address).
  Runtime services (user ops, mod hooks, faults) are bracketed by `SPILL_OUT`/`SPILL_IN` that write/reload registers and flags.

**Known limit:** a dynamic transfer to an address that is not a leader reports `no statically translated instruction at 0x...`
(the default shape has an entry for every instruction). The leader set is deliberately generous (see above) and the boot prefix,
the x87/SEH/widescreen/resource tests run clean, but a path the tests do not reach could still hit it. If it ever does, the
address in that message is all that is needed to add it as a leader.

## Numbers (console only, one Ryzen laptop, best of several runs; instruction counts identical in all)

| Benchmark | default shape, x86-32 | `--reg-params x86:3`, x86-32 | ratio |
|---|---|---|---|
| JDLZ decompress `GLOBAL/InGameCommon.lzc` (`fast_resource_tests`) | 1215-1245 M instr/s | 2140-2250 M instr/s | 1.8x |
| game hash routine, calls + loops + tables (`speed_fast --bench-hash`) | 1230-1300 M instr/s | 4190-4770 M instr/s | 3.4-3.7x |

JDLZ only (page 573, `tools/spike/jdlz_bench.cpp`, `tools/spike/build_bench.sh`), to see what each ingredient is worth:

| Build | M instr/s |
|---|---|
| x86-32, default shape | 1092-1240 |
| x64, default shape | 1308 |
| x86-32 / x64, default shape with a per-page local register copy (`--local-regs`) | 351 / 510 |
| x86-32 `--reg-params x86:0` (no register arguments, superblock functions + `__restrict` + register budget) | 2281 |
| x86-32 `x86:1` / `x86:2` / `x86:3` / `x86:4` / `x86:5` | 2401 / 2403 / 2409 / 2289 / 2167 |
| x64 `--reg-params x64` (all eight in host registers) | 2543-2571 |

Reading: most of the gain comes from the superblock structure (counters, flags and `__restrict` registers) rather than from the
number of argument registers; on x86-32 more than ~3 argument registers hurts (regcall has five argument registers, `c` and
`bud` take two). A 64-bit host adds only ~7% on the tight loop over the 32-bit one, so this does not by itself require the x64 port.

Code size: launcher `.text` 44.8 MB vs 43.5 MB (+3%); generated sources 374 MB vs 212 MB (boilerplate per function); full build ~5.5-8 min
with 16 jobs.

Not measured: frame rate in the game (graphical runs are the user's). Expected: translated code was ~65% of the main thread; if it
becomes 2-3x faster on average the frame time drops accordingly, but D3D/driver time (~10%) and the bridge stay.

## Use

```powershell
.\build.ps1 -Package      # generated_fast/ (this shape), build32/, ctest, dist\NFSU2-static
```
or by hand: `python tools/generate_fast.py`, then
`cmake -S . -B build32 -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_FLAGS=-m32 -msse2"`
and `cmake --build build32`. All `ctest` differential tests that apply (`fast_dynamic`, `fast_dynamic_boot`, `fast_resources`,
`fast_platform`, `fast_seh`, `fast_widescreen*`, `x87_host_fpu`, `launcher_cli`, `reg_entries`) pass on this build.

Not covered: `nfsu2_fast_trace` (difftrace) is not implemented for this shape (generate with `--reg-params off` for it); `--reg-params x64` generates code but the platform
layer (`native32.cpp`) is 32-bit only, so only the benchmark harness in `tools/spike/` runs it.

## 64-bit hosts: hashed jump-table predictions and hidden globals (2026-12-18)

* A BRANCHIND through a jump table of the image (`jmp [table + idx*4]`) used to try its table's blocks with `switch(t__)`. On arm64 and x86-64 a
  switch over sparse addresses is a binary search of several data-dependent branches (jump tables of interpreter-like code: the cluster
  0x660000-0x66a000). From 6 predicted blocks on (`gen_regs.HASH_MIN`, `HASH_HOSTS` = x86_64 and aarch64; the 32-bit output is unchanged) the page
  now has a `static const PredEnt kP<function>_<n>[]` per site, a perfect hash found at generation time (`perfect_hash`: `(addr * M) >> shift`, load
  factor between 1/4 and 1), and the site does one multiply, one load, one compare and one indirect tail call to the same block. A miss falls through
  to the dispatch as before. A hit leaves like a static transfer to one of the table's blocks, so it stores only the flags that those blocks observe
  (the union of their live-in), not what an unknown target may observe.
* `fast_arena.hpp` redeclares `g_arena_base`, `g_speed_predict` and `g_native_hook` as hidden (not on Windows): a block reaches them with adrp+ldr
  instead of a GOT load (one dependent load less at the entry of every function on arm64).
* Check of the generated tables: every key sits at its slot, size = 2^(32-shift), 249 sites in the 64-bit pages. Programs built from the same
  sources must be regenerated (`generate_fast.py --host aarch64 ...`); a PGO profile of the previous code is out of date for the changed functions.

* aarch64: the lookup in the recent-transfer cache of `ent_dispatch` (`g_dispatch_cache`, 1024 entries) is done at each dynamic transfer itself
  (`gen_regs.INLINE_DISPATCH`, after the predicted blocks), so every RETURN/CALLIND/BRANCHIND site has its own indirect branch instead of all of them
  sharing the one `br` in `ent_dispatch`, which is predicted from the global history alone; a miss still calls `ent_dispatch`. About 32,000 sites,
  roughly 40 bytes each. `generate_fast.py --no-inline-dispatch` gives the previous shape for comparing on the phone.

* Virtual x87 on a 64-bit host (aarch64 by default): the 87 `CALL 0x75dd28` (the CRT's `__ftol`) are replaced by the function's steps in place
  (`gen_regs.ftol_inline`; checked against the bytes of the function; `--no-inline-ftol` to keep the calls). The effects are the function's: the
  stack words below ESP (the pushed EBP, the control word and the converted value), EAX, EDX, ESP, the x87 stack and control word, the five flags
  of `OR AH,0xc`, the 15 instructions of budget. No call, no RETURN with its indirect branch. `tools/test_ftol_inline.py` (ctest `ftol_inline`)
  runs the generated block against the function written instruction by instruction on random registers, memory, flags, x87 stacks and control
  words: 40,000 trials, no difference.

## 64-bit hosts: flags at dynamic transfers, return predictions by heat, the arena base as an argument (2026-12-20)

Three changes of the 64-bit output (`--host x86_64 | aarch64`; the 32-bit output is byte for byte what it was, checked on five pages).

### Flags at dynamic transfers (`--entry-flags checked`, the default on the 64-bit hosts; `all` gives the previous shape)

`flaglive.solve()` says that a RETURN, CALLIND or BRANCHIND observes every flag, so every function computed and stored CF, PF, ZF, SF and OF of its
last arithmetic instruction before returning (`add esp,8; ret`), every switch before its jump, every virtual call before the call. Almost nobody
reads them: of the 68,683 return sites of the program, 7 read an arithmetic flag before writing it.

`flaglive.solve_entries()` takes the observers from the call/return structure instead:

* a RETURN observes what the return sites of the callers of its function observe (a function is what an entry reaches without following calls; the
  callers of a function that the image names, by a constant or a stored word, include every CALLIND);
* a CALLIND observes what its own return site observes (a native callee leaves the flags alone);
* a BRANCHIND with a table of `tools/static_jump_tables.json` observes the table's destinations; without one it is a tail call through a pointer and
  observes what a RETURN at that place would;
* a mod's run-time changes of the control flow are edges too (a retargeted call, a nopped instruction, the range a hook replaces);
* every other flag byte (DF, AF, the system flags) is observed by every dynamic transfer as before.

`flaglive.fold` goes with it: an operation of a straight-line instruction whose result is a constant whatever its other inputs are becomes the
COPY of that constant, so it reads nothing. Ghidra writes `SHL r,2` as `CF = (count == 0) * CF | (count != 0) * new`, which made every shift by
a constant read the flags before it. The folded list is the one the liveness reads and the one the emitter prints (`analyze` and `prune` both
take it from `flaglive.folded`); only the operand sizes the typed lowering covers are folded, with the values that lowering gives.

From 16e13ef to 0bf18dc the fold was a mark for the liveness only ("this operation reads nothing") while the emitter went on printing the whole
operation: the producers of its temporaries were pruned and the operation read bytes of the scratch array `U` that nothing had written. 9,806
instructions had one (SHUFPS and PSHUFD with a constant selector, the flags of SHL/SHR/SAR/AND by a constant, ...): `D3DXMatrixMultiply`
returned NaNs. Two checks stand against the whole class now: the generation stops at an instruction with an operation that reads a temporary
which some path inside the instruction does not write (`flaglive.unwritten_reads`, exact for the P-code's own branches; the export itself has
none), and `tools/test_flaglive_prune.py` runs each instruction and what `prune` leaves of it on the same random state, the temporaries
starting different on each side, and compares registers, memory writes, STOREs, CALLOTHERs and transfers (ctest `flaglive_prune` on
hand-written instructions; `--export export` for every instruction of the game, each distinct shape once).

Result: 31,780 dynamic transfers kept five flags each; now 31,773 keep none and the other 7 keep 19 between them (the returns of a CRT helper that
hands ZF to its caller, three functions around a PUSHFD). P-code operations left after pruning: 3,960,684 -> 3,646,150.

**What it assumes, and where that is checked.** The analysis is exact if no dynamic transfer lands on a block that reads a flag which the transfer
did not keep: a RETURN that does not go back to a caller of its function, a pointer to the middle of a compare-and-branch, a jump table the JSON
does not know. That is not left to trust. The blocks that read an arithmetic flag before writing it are known (`Program.flag_entries`: 1,460 of
177,682; 1,321 of them only static jumps reach, 122 are stored words that happen to equal a code address, 12 are starts that Ghidra put inside a
function or on a CRT helper, 5 are return sites), and such a block is entered from the dispatch only after `need & ~c.flag_ok == 0`, where
`Cpu::flag_ok` is the mask the transfer kept:

* a transfer writes `flag_ok` on the paths that reach the dispatch (`ent_dispatch`, `ent_native`, the return to the dispatch loop when the budget
  is used up); a static transfer that returns to the dispatch loop writes what its target reads;
* the dispatch of both hosts checks those entries (`ent_<page>`'s switch; on aarch64 also the hash table's miss path, which never puts one in the
  transfer cache), so a cache hit is never such a block;
* a prediction (return site, jump-table block) names one only if the transfer keeps its flags.
* a mod hook's own transfers (the return of a hook of mode `function`, a handler's redirection) keep what was live at the hooked instruction: the
  handler is native code and leaves the flag bytes alone. The return of a function hook also tries the function's return sites first, like a
  RETURN (a hooked function may be entered tens of thousands of times a frame).
  A handler that does the function's work and sets `c.pc` to the return address (a `before` hook at a function entry) gets the same predictions.
  What native code cannot do is hand a flag back: if a caller of a hooked function reads an arithmetic flag right after the call, the entry check
  stops there. The generator lists those return sites when it runs (`WARNING: hook at ...`, and a count line `Hooks at called instructions:`),
  for every direct call whatever pages are generated; `--hook-flags error` makes them fail the generation. Indirect callers need no look (no
  return site of an indirect call reads a flag).

A violation stops with "dynamic transfer to 0x..., a block that reads flags the transfer did not keep" (`flag_entry_violation`, a `Fault` like the
missing instruction), instead of running on with stale flags. Outside the image the assumption is the calling convention: code that the translation
does not see (the audio banks' functions, run-time code) does not read the arithmetic flags it is entered with.

The check compares with what is live at the entry, which for a function that passes the flags through to its RETURN is what any of its callers
reads afterwards. If the return site of an indirect call read a flag, every function the image names would be such an entry and the indirect calls
that keep nothing would stop at them; the generator refuses that case (`--entry-flags all`). It does not occur in this program.

`tools/test_flaglive_entries.py` (ctest `flaglive_entries`) runs the solver and the fold on small hand-written programs.

### Return predictions by heat (`--heat FILE`, default `tools/block_heat.json`; `--heat none` for the order of the call sites)

A RETURN tried the return sites of its function's callers in the order of the call sites' addresses, four at most. `tools/block_heat.json` is the share
of the game thread's samples per block from three simpleperf profiles on a phone (free roam twice, a race). Weighted by it, the first candidate was
right for a third of the returns and one of the four for 61%; a function with a hundred callers paid four compares for nothing. Now the candidates
are ordered by the heat of the return-site blocks (first right for 73%, four for 92% by the same estimate). On aarch64, where a miss costs only the
lookup in the transfer cache at the site, a candidate is tried only if it takes a quarter of what is left, and a RETURN the profile has not seen with
more than four candidates tries none. A prediction is an exact compare, so the order changes time, not results.

### The arena base as an argument (`--no-arena-arg` to turn off)

Every block function began with the load of `g_arena_base` (adrp + ldr on arm64): nothing lives across the tail calls but the arguments. It is now
the argument `ab`, after `c`, passed on like the guest registers (`NFSU2_ARENA_ARG` in `fast_arena.hpp`).

`-DNFSU2_SPEED_PREDICT_ALWAYS` (optional, `fast_arena.hpp`) makes the pages take the predictions without reading `g_speed_predict`.

Checked: the output of the 32-bit shape is unchanged (five pages, `--host x86_32 --reg-params x86:3`, against the generator before the change).
x86-64: `speed_fast64` built from the regenerated pages (`--host x86_64 --x87 double`) and `tools/test_fast64_boot.py` against the reference three
times (the same 76 imports each time); `ftol_inline` 40,000 trials; `flaglive_entries`. aarch64: `dispatch.cpp` and fourteen pages compile with the
NDK's clang; in the six pages with the most samples (0x669, 0x5bc, 0x660, 0x663, 0x40c, 0x661) the static instruction count falls by 9% to 15%
and the loads by 13% to 20% (block 0x66985e, the hottest switch: 112 -> 78 instructions, 17 -> 7 stores). Not done here: nothing ran on an arm64
device and no frame rate was measured; the launcher and the other test programs were not rebuilt; the 32-bit configuration was not compiled.
Programs must be regenerated and fully rebuilt (`Cpu` has one more member, the block functions one more argument); a PGO profile of the previous
code is out of date.

## 64-bit hosts: x87 runs at precision control 24 in single precision (2026-12-20)

The game runs with the x87 precision control at 24 bits. The double policy of the virtual x87 (`x87v.hpp`) computes every `+ - * / sqrt` in double
and rounds the result to a float value (`round24`: a conversion to float, a test of its exponent, a conversion back), so a chain of float
operations paid two or three conversions per operation on its dependency chain (blocks where `fcvt` is over 5% of the instructions hold 24% of
the block samples of the free-roam profile on the phone).

A run of x87 instructions (`x87_run_plan`) with arithmetic in it now has a second version in front of the first (`x87_float_plan`,
`x87_float_text`; `--no-x87-float-runs` to turn it off), taken when the control word says 24 bits at the start of the run. In it a slot of the
cached stack is a float where the instructions say so (what `FLD m32`, `FILD m16`, `FLD1`/`FLDZ` push and what every arithmetic operation leaves)
and a double elsewhere; which one is a constant once the run is inlined (`FltStack`, the mask `fm`). `float op float` is then one single-precision
instruction, a store to m32 writes the float, a compare compares floats.

The results are the double policy's:

* `float(a) op float(b)` is the exact result rounded once to 24 bits; `float(double(a) op double(b))`, what `round24` returns, is the same value
  (double rounding is innocuous for these operations with 53 >= 2*24+2 bits). Both are taken only when the float's biased exponent is 2..254;
* an exact zero is the same zero;
* everything else is not computed there: a result below the float's normal range (the x87 keeps the extended exponent), an overflow, an infinity,
  a NaN, and `FLDCW`. `finsn` returns false before it has changed anything, the float slots become doubles again (`XFL`) and control goes to the
  same instruction of the double version of the run (`XG<address>`), which is the code that ran before. The single-precision version never merges
  back, which is what lets the compiler keep the floats as floats;
* the instructions that are not arithmetic run the common semantics (`Fpu::run_on`) on the two kinds of value.

Which NaN an operation on NaNs gives (sign, payload) was already the compiler's choice in the double policy (it may commute the operands or move a
negation into them), and stays so.

`tools/test_x87_float_runs.py` (ctest `x87_float_runs`) builds random runs of the encodings a run may hold, in the shape the generator emits, and
runs both versions on random stacks, operands (zeros, subnormals, infinities, NaNs, the ends of the float range) and control words: the register
file and the memory must be the same bytes, every NaN counting as the same NaN. 800 runs, 4,000,000 trials, no difference.

On arm64 (NDK clang, static): the fall-through path of block 0x5bc3c0 (the block with the most samples among the x87 ones) goes from 283
instructions with 41 conversions to 185 with 5; an operation is the instruction itself plus the exponent test (four instructions and a branch
that is not on the dependency chain). The two versions make the pages with much x87 10% to 14% larger. Not run on a device here.

Checked: `x87_float_runs`; x86-64 `speed_fast64` rebuilt from the regenerated pages (every page compiles with the two versions) and
`tools/test_fast64_boot.py` the same as the reference three times (the boot runs at 53 bits, so it shows the gate, not the float version);
`ftol_inline`; the 32-bit shape's output with the virtual x87 is unchanged (five pages). The 32-bit configuration was not compiled.
