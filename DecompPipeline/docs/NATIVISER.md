# The nativiser: from a judged translation to native speed

Status: design, 2026-11-24 (branch `nativiser-design`, not merged). Nothing here is built yet.

The user (2026-11-24): "We should have a structure and set of questions our translator should answer after completing
all functions [...] The answers should then be, where is the wastage." And: "This is where we need a nativiser tool,
that can reuse our benchmarking tool, give answers to these questions, and tell an agent what exactly it needs to do to
fix it, if automation hasnt been able to handle it." The benchmarker works "in priority order. Highest cost fixed first,
automation first if it makes sense". Automation is only for what is agnostic across a console's games (or all
consoles); one game's hard-coded function never gets automation of its own: it becomes a work order.

The nativiser sits after the judge. Its input is a game whose raw C (translator) and readable C are judged; its output is
a third codebase, nativised C, that keeps the same behaviour and pays less of the emulation's overhead.

## 1. What our translated code pays today (audit, 2026-11-24)

Static audit of the emitters and of sampled output: Power Stone 2 (SH-4, live core-kit tree, 10 functions including
the two hot ones, plus a 200-function sample for the stack figures) and Dragon Force (SH-2, `research/judge-df-a`, 8
functions plus a 60-function sample). Counts are occurrences in the source text, not executions.

| # | Overhead | Dreamcast (SH-4, translator C in the port) | Saturn (SH-2, translator C in the port) | Paid per | Agnostic fix |
|---|---|---|---|---|---|
| 1 | Memory access | Inline (`port/runtime/tx/tc_rt_inline.h:84`), guest pointer = host pointer, no swap; but every access is `volatile` and pays 2 range compares (`TCX_ABSENT`, :69) plus a spin-mask test on `rd32` | Out-of-line call per access (`port/saturn/sat_mem.c:297`, :336): read ring write, poll counter, cache-through fold, 2 range compares, `bswap` | instruction | Yes: inline fast path (DC precedent gave 28%, `perf_report.py` GAINS); drop `volatile` and checks for proven RAM bases (r15, globals) |
| 2 | Registers | C locals inside a body (good); r8..r14, fr12..fr15 (whole FPU where flagged) written to globals at every call and exit and re-read after; the guest stack is guest memory: PS2 sample 9,078 of 10,899 loads and 1,014 of 2,587 stores are `r15`-relative | Same model: `sh4_set_r(14,r14)` before / `r14 = sh4_r(14)` after each call; DF sample 840 of 1,711 loads and 471 of 1,027 stores are `r15`-relative, each a swapped out-of-line access | call; instruction (stack) | Yes: frame promotion (non-escaping stack slots to locals) and callee-saved sync only where a callee reads them |
| 3 | Flags, delay slots | `t` is a C local, set where the instruction sets it; dead sets are left to the compiler. Delay slots folded at translation. Not a runtime cost except `sh4_set_t` at exits | Same | none / exit | n/a |
| 4 | Calls | Every call, even to a constant target, is `tc_call` (`tx_rt.c:356`) -> `call` (:335: prof, work count, perf stack, hooks) -> `call_target` (:273: 12 global writes, overlay lookup, hashed glue cache :154) -> generated glue -> `fn_X` -> `port_tx_enter` (:99, a stack scan when args > 32 bytes) -> `body`. Args go through a 24-word `TcArgs` | `tc_call` (`sat_call.c:470`): save-state check, work count, a yield every 4096 calls, binary search `find`, task, logo, movie, menu and trace checks, depth stack, r8..r14 copy, feature hooks, `run_frame` writes the 8 stack words to guest memory | call | Yes: direct C call for a constant target whose callee is nativised (the glue's work done at build time); hooks stay as a build-time list |
| 4b | Local subroutines and computed returns | A `bsr` into its own body (hand-written asm) is `pr = ret; goto` and each `rts` becomes a full state sync (25 global writes) then a linear `if (pr == ...) goto` chain: 8c188422 has 1,722 compares over 82 return sites, 8c18bf20 1,344 (translate.py:721, :2131) | Not seen in the sample | call (internal) | Yes: return-site switch, state sync only on the real exit |
| 5 | Bookkeeping and guards | `work_add` / `g_work_on` counters, `g_prof_on`, `g_perf_on` and hook tests per call (cheap branches) | Per call: as row 4; per access: the poll counter. Overlay translations (off in the live build) start with `sat_resident` (4 guest reads, `sat_call.c:140`) and `find` re-checks duplicates | call | Partly: counters compiled out of a nativised body; guard once per overlay load, not per call |
| 6 | FPU modes | Modes followed statically; `sh4_fschg()` stays a runtime call on mode switches (32 in 8c188422, 65 in 8c18bf20); paired moves split in two; `/fp:strict` | No FPU | instruction (switches) | Yes for `fschg` pairs whose mode is known both sides |
| 7 | Wait loops | Only where named: `spin_waits` in project.json -> `tc_spin` (translate.py:380), `port_spin_word` (`tx_spin.c`) | A runtime guess: `sat_busy_poll` every 65,536 reads, `sat_poll_hint` on cache-through reads (`sat_mem.c:302`). DF live: the game polling a flag is 1.4-2.3 ms mean, 6.3-7.1 ms p99 per tick (U071 ana4) | tick | Yes: a detector over the code (loop with no stores, exits on a load) for every game |
| 8 | Build | Game C at `/O1 /fp:strict /arch:SSE2`, 32-bit (`port/CMakeLists.txt:34`, :46 `PORT_GAME_O2` OFF); kit at `/O2`; no `/GL`/LTCG, no PGO, no cross-TU inlining (one TU per function) | Same flags | all | Yes: `/O2` + LTCG for nativised C (judge stays `/O1`) |
| 9 | Readable C | Real pointers, structs, direct C calls, host frames: removes 1, 2, 4 and 4b for what it covers; still `/O1`, 32-bit, and a translated callee still goes through glue. PS2's hot two are translator C | Big-endian `be_get`/`be_set` (`runtime_rd/rd_be.h`): an inline swap, no call | - | Readable C is the end state per function; the nativiser covers what it does not |

Three findings carry most of the weight:

1. **Calls are the dearest unit.** A guest call costs four out-of-line host calls, ~60-80 memory operations of
   argument and state shuffling, and on Saturn a dozen feature tests and a binary search. PS2's 200-function sample makes
   987 calls; DF's 60 make 418. None of this is behaviour: it is the judge's call model kept in the play path.
2. **The stack and the callee-saved registers live in guest memory.** Half (DF) to most (PS2 sample) of all memory
   operations are `r15`-relative spills; on Saturn each is an out-of-line, byte-swapped call. PS2's two hot draw
   functions also pay a full 25-word state sync and up to ~90 compares at every internal return.
3. **The Saturn memory path is where the Dreamcast was before its accessors were inlined** (the change that gave 28% of
   a heavy frame). Dragon Force's live tick is dominated by the interpreter and by polling, which no change to translator
   C touches: those are taxonomy rows 1 and 2 below, not memory overhead.

## 2. The report every game answers once translation completes

One fixed report, `nativiser report`, written to the game's `.work/nativiser/<date>/REPORT.md` and `.json`. The first
line is the coverage line ("Raw C and readable C both 2,731 of 2,731"); each later answer names its data source.

### A. Can we measure it
| Question | Source | Exists? |
|---|---|---|
| Is the exact build identified (disc hash, exe sha, kit and game commits)? | game log header; `live.json` | yes |
| Does a saved state open and reach a named scene, for each standard scene (front end, play, heavy play)? | `perf.py template` / `check`; scene states | yes (per game by hand) |
| Is each scene found by a rule that survives a rebuild (a log line or guest address, not a blank number)? | template `--end-at-log` | partly |
| Which call is the game's own update, on which thread, how often per blank? | fixed-clock call counts (`perf.py all`'s profile pass), `prof_calls.c` | partly: the root is not named |
| What marks one tick from the next and which clock is game time, so a pause or load is not a lost tick? | `run.ticks.csv` tick rows | yes |
| Can anything else change memory we rely on (interrupts, second CPU, DMA, overlays, self-modifying code)? | `written_code`, overlay table, slave-CPU call counts, `sat_check_report` | scattered; no single answer |

### B. Where does each tick go
| Question | Source | Exists? |
|---|---|---|
| p50/p99 make time per scene against the bar (60 fps now) | `perf.py segment` | yes |
| Tick split: game code (translated / readable / interpreted), kit parts (video, audio, disc), waits, system | `run.ticks.csv`, `late-*.json` | yes |
| Top functions by inclusive and self time, with call counts | sampler + `perf_map.py` + fixed-clock counts | yes |
| Per function: which codebase runs it (readable, translator, interpreter, stub) | `tx_port.py` pick, `gen_saturn` table, interpreter address list | yes, not joined |

### C. Where is the waste, and of which kind
| Question | Source | Exists? |
|---|---|---|
| For each top-N function: its waste kinds (taxonomy, section 3) and the share of its cost each explains | static scan of its C + per-function counters | **no** (new: `nativiser scan`) |
| Per-call overhead per function: calls/tick x measured cost of the call path | fixed-clock counts + a micro-benchmark of `tc_call` per kit | **no** (new) |
| Memory operations per tick, and the share that are stack-relative | per-function static counts x call counts | **no** (new) |
| Time in interpreted code, by address, and its idle share | interpreter profile (`Dragon Force/.work/interp-prof`, in progress) | being built |
| What a fix would give back, as a range with its precedent | `perf_report.py` GAINS + the transform ledger (section 4) | partly |

### D. How well do we know the code (difficulty rating)
| Question | Source | Exists? |
|---|---|---|
| Functions/globals/structs with names and types: count and share of the tick | readable registry (`state/readable.json`), headers | yes |
| Is the call graph complete from the update root? Unknown targets | TcGraph/TcCalls + `dispatch_report` ("by argument words", "no host function") | yes, not summarised |
| Can indirect calls be followed (tables, callbacks, stored pointers)? | `dispatch_report`, translator switch tables | partly |
| Is there readable C to confirm meaning for each top-N function? | `state/readable.json` | yes |
| Is each replaced function proven for this exact build (judge PASS with sha) and can the tool find it again after a rebuild (byte signature, not address)? | judge results rows (sha256), TcSig/TcSigs | yes / partly |

The rating is a letter per game (A: named, typed, complete graph, readable C for the top 20; D: none) and per top-N
function, so a work order says how much an agent must discover before it edits.

## 3. Waste taxonomy and detectors

| Kind | Detector (benchmark + static) | Automatic fix | Agnostic? |
|---|---|---|---|
| Interpreter fallback | sampler time in the interpreter; interpreter address list | Translate the code (overlay translation with guards) | Yes (per CPU) |
| Idle / poll loops | Static: a loop whose body has no stores and no calls and whose exit tests a load (or a hardware read); dynamic: `wait_poll` share, the same address read N times unchanged | Wait for the event (blank, interrupt, other CPU's write) in place of the spin, as `tc_spin` | Yes (per CPU; the event per console) |
| Copy / fill loops | Static: a loop that only loads from p, stores to q, steps both (or stores a constant); dynamic: self time in it | `memcpy`/`memset` with the byte-order and alias rules kept (overlap and mirror views checked) | Yes |
| Math helpers | A call to a known runtime routine (SHC divide, multiply, sqrt) by signature | Inline native expression with the guest's exact results | Per toolchain (signature list), not per game |
| Hot tiny callees | Fixed-clock count high, body under ~20 instructions, constant call sites | Direct call (or inline) skipping the call path | Yes |
| Call-path overhead | calls/tick x path cost; `tc_call` share in samples | Direct C calls with build-time glue; state handed in locals | Yes |
| Internal returns (local subroutines, computed PR) | `if (pr == ...)` chains, `bsrl` in translator metadata | Return-site switch; sync only at the real exit | Yes |
| Memory-access overhead | Accessor self time; static count x calls | Inline accessors; no checks or `volatile` for proven RAM bases | Yes (per console's memory map) |
| Register and stack spills | `r15`-relative share; callee-saved syncs per call | Frame promotion: stack slots whose address never escapes become locals; callee-saved state passed only where read | Yes |
| FPU mode switches | `sh4_fschg` per tick | Fold switches whose both sides are known | Yes (SH-4) |
| Emulated hardware in the play path | Kit parts in the tick (VDP1, VDP2+compose, sound CPU) | None here: kit work (a native renderer or HLE), handed to the kit's owner | Shared per console, outside the nativiser |
| Heavy game logic (genuine work) | High self time with little of any kind above | None: work order for a native rewrite proven by replay | Per game: work order only |

A kind is "automatic" only if its detector and transform know nothing of one game: they read the CPU's code, the
console's memory map and the translator's metadata. Anything matched by address goes to a work order.

## 4. The pipeline

```
perf.py segment (per standard scene)  ->  nativiser rank   (functions and kit parts by measured ms/tick, highest first)
                                       ->  nativiser scan   (static kinds per function, section 3)
                                       ->  nativiser judge  (apply where out of date, judge the hot set raw and as built,
                                                             record, report section: see "The judge built in")
                                       ->  one replay per transform, off = identical
                                       ->  perf.py segment again (A/B, interleaved, same machine)
                                       ->  nativiser orders (work orders for what is left over a threshold)
```

- **Rank** joins `late-*.json` / sampler rows with the fixed-clock call counts and the codebase of each function.
  Order is by ms per tick at p99 of the heavy scene; ties by the share of late frames.
- **Classify** each ranked item with the detectors; an item can carry several kinds, each with its estimated share.
- **Apply** runs only transforms on the transform ledger (`docs/NATIVISER_TRANSFORMS.md`, new): each row names the
  transform, the consoles it applies to, its switch, its proof, and the gains measured on each game so far. A transform
  is added to the ledger only when it is agnostic (section 3).
- **Re-benchmark** keeps a transform only if the A/B difference is outside the run-to-run spread.
- **Work orders** (`orders/<rank>-<addr>.md`), one per item still above 2% of the tick: function and scene, measured cost
  (ms/tick mean and p99, calls/tick), its kinds and why automation declined each one (no agnostic transform; transform
  refused, with the refusal; transform made no measurable gain), the difficulty letter, what readable C exists, and the
  proof needed (judge vectors for the function, one replay with zero differing frames, the A/B benchmark).
  An agent works the orders in rank order; each order ends with its measured gain written back.

## 5. The third codebase

- **Where:** `decomp/main/native/` in each game's workspace, beside `harness/`, `translated*/` (raw C) and `readable/`.
  Generated files are never edited by hand: `native/gen/ADDR.c` comes from `nativiser apply`, `native/src/ADDR.c` is
  an agent's work order result, and `native/state.json` holds per file: source sha (the judged raw or readable file it
  came from), transforms applied, the judge verdict of the nativised file, its gain.
- **Regenerated** whenever its source's sha changes (a re-judge), like `tx_sqfast.py`'s copies today: the judged file is
  never touched; the build includes the nativised copy only when its row says PASS and the sha matches.
- **Switchable:** one game.json switch per transform (`native: {"direct_calls": true, ...}`) and one master switch;
  off builds exactly today's files. The pick order per function becomes: hooks and kit, then native (if on and PASS),
  then readable, then translator C, then interpreter.
- **Proven:** every nativised file passes the judge on the function's existing vectors (the judge already runs any C
  against the oracle); one replay of the heavy scene shows no differing frame with the transform on versus off; the
  Saturn fallback check (`sat_check_report`) and the Dreamcast lockstep stay available as answer keys.
- **Agnostic layering:** shared across consoles: rank, report, work orders, the C-level transforms that only rewrite
  the raw-C form (direct calls, internal returns, frame promotion, copy/fill, hot callees). Per CPU: the decoder-level
  detectors (poll loops, local subroutines, math helpers by signature), the memory map for proven-RAM bases, the FPU
  mode fold. Per console kit: the call path and its glue, the wait-for-event primitive. Per game: nothing but its
  game.json switches and its work orders.

## 6. First milestone (M1) and the next three

**M1: the call path and the accessors, on Power Stone 2 and Dragon Force (translated code only).**

1. `nativiser rank` + `report` (sections A-D, with C's rows from a first `scan`) for both games from existing
   `perf.py segment` runs: one fight state (PS2) and the map state (DF); the scan reuses the counts made for this audit.
2. Three transforms, both consoles: (a) inline memory accessors with the checks removed for `r15` and constant RAM bases
   (Saturn: the DC `tc_rt_inline.h` pattern with `bswap`); (b) internal-return switch and exit-only state sync (SH-4
   translator output; the SH-2 detector reports zero sites if none); (c) `/O2` for nativised files (the
   `PORT_GAME_O2` switch already exists).
3. Proof per transform: judge vectors on every changed function, one replay each game, off = identical.

Expected gain, from section 1's numbers and the measured precedents (estimates until the A/B runs):
- PS2: translated code is ~60% of a fight tick (p99 4.8-6.8 ms on the user's laptop); the two draw functions are 21.5%.
  The return chains and syncs are a fixed tax on every internal return in those two; with (a) and (c) a 10-25% cut of
  translated time is plausible: about 0.3-1.0 ms off p99.
- DF: game code is 3.6-4.4 ms mean / 8.3-9.5 ms p99 per tick, mostly interpreted. M1 touches only the translated share;
  the out-of-line accessors are the same case that gave the Dreamcast 28%. Expect a small gain (0.2-0.6 ms) now, and
  the full one when the overlays leave the interpreter (card `ovl`).

**M2: the call path, registers and the stack.** Designed in full in `docs/NATIVISER_M2.md` (2026-11-24): ranking that
counts the call path in ms first; the rewriting passes become the nativiser's input, so M1's hottest functions come
back; then direct calls and an O(1) call table, register summaries checked by the judge, internal returns as local
edges, stack slots as locals, small-callee inlining only if LTCG misses, and the SH-4 FPU mode fold. Each transform is
switchable, with its fall-backs and a per-console table. The largest static tax in section 1.

**M3: the poll-loop detector** in translator and interpreter for every game: DF's 1.4-2.3 ms mean / 6-7 ms p99 polling
is the target number; Dreamcast games lose their hand-named `spin_waits`. A compiler barrier on every backward branch
is the safety net for dropping `volatile` (`NATIVISER_M2.md`, section 6).

**M4: work orders** for what is left: PS2's model and shadow draw if still over 2% each, and the kit's emulated video
(DF VDP2+compose 2.1-4.0 ms, VDP1 1.5-3.1 ms mean per tick) handed to the kit as hardware work, not translator work.

## 7. Reuse and new

Reused as they are: `perf.py segment` / `all` / `report` and `perf_report.py` GAINS; `perf_map.py`; the fixed-clock call
counts (`prof.c`, `prof_calls.c`); `work_count.h`; `dispatch_report`, `port_stub_hot`; the judge (`dp_judge.py`,
`regress.py`) and `cfgcheck`; `simplify.py`'s switchable passes (the pattern for transforms); `tx_sqfast.py` and
`tx_edits.py` (the pattern for a generated copy of a judged file); `sat_check_report` and the DC lockstep (answer keys);
TcSig/TcSigs (signatures that survive a rebuild); `readable.json` and TcGraph (difficulty).

New: `port/tools/nativiser.py` (rank, scan, report, orders; it reads, it never runs a game itself: runs go through
`perf.py`), the transform ledger `docs/NATIVISER_TRANSFORMS.md`, the `native/` workspace folder and its state file, the
three M1 transforms (as passes beside `simplify.py`, one per CPU where the C differs), and one micro-benchmark of each
kit's call path. Nearest existing for the tool: `perf_report.py`, which ranks by tier but knows nothing of waste kinds
or the code; extending it past its cap would mix static analysis into the sampler's reader, so the scan is a new module
that `perf_report.py`'s output feeds.

## M1 results, admission rules, ram_access

Moved to `docs/NATIVISER_M1.md` (2026-11-25): M1's measured gains (o2 about 4.9% and ret_switch about 1.5% of Power Stone 2's game time), the judge running the copy as built, ram_access tried and removed, and the five admission rules.

## The report (`nativiser report`, 2026-11-25)

The user, 2026-11-25: "The purpose of the tool is to highlight what should be fixed and how as well, not just
auto-fix", and "we should be checking if these still happen / exist, that would help understand if the tool is
working". So the report is judged by whether it finds waste known by counting, not by a frame rate.

`py -3.12 port/tools/nativiser.py report --seg NAME=DIR [--calls NAME=FILE] --map EXE.map --c-dir DIR ... --console C
--game-json FILE --out DIR` writes `REPORT.md` and `report.json` (code: `port/tools/nativiser_report.py`).

- **Input:** one perf.py segment per scene, kept with `--keep`, and optionally the kit's `--prof-calls FILE` from a
  run of the same scene (calls counted by caller and target). Saturn's kit has both; `--prof-calls` and the
  interpreted shadow stack are switchable, and with them off the build is identical (live vs branch vs branch with
  `--prof-calls`, Dragon Force fixed-clock replay of 9,307 frames: 0 frames, 0 of 16 RAM dumps and the sound differ).
- **Per scene:** tick mean, p99 and worst against 16.67 ms per tick part, naming the machine. MAGNUS and laptop2
  rank only.
- **Per guest function:** ms per tick, self and inclusive. A sample is put in one bucket from the kit's section and
  the exe function it was in, and charged to a guest function from the sampler's stack, which includes the
  interpreter's frames. Call-path time goes to the caller in proportion to its counted calls (without counts, to the
  frame under the callee, and the report says so).
- **Waste class with evidence:** the bucket for time outside the function's own body (interpreter, call dispatch,
  memory helpers, time model, hardware, library, native, resume). For time in its own body, a class from its
  generated C:
  - a wait/poll loop: a loop with reads and no stores or calls, when such loops are all the function's loops or
    the function is small;
  - a math helper: a function whose only work is the CPU's divide unit (SH-2: `ffffff00`-`ffffff1f`);
  - otherwise genuine game logic.
  The rules read the CPU's code and the console's memory map only. A poll's reads and a divide's unit accesses count
  as that class, not as memory or hardware.
- **Fix:** an existing transform, a designed one (section 3, NATIVISER_M2), kit work, or a work order. A work order
  is raised when a function's `heavy`, `native` and `library` time together pass `--order-ms` (0.25 ms per tick).
- **Closing sections (2026-11-25, `port/tools/nativiser_priority.py`):** "Top priority for performance (left
  alone)" and "Automation: what is left to build", with a summary line under the heading; work orders are printed only
  with `report --orders on` (see the current focus below). `nativiser_priority.py rerender --json` renders a saved report.
- **Totals per scene:** what automation could remove, what work orders cover, and what is not CPU game code (kit
  chips, time model, system, resume). Polling and pacing are shown apart: freeing a wait shortens nothing until the
  wait becomes an event.

**Measure from a replay from boot at a fixed clock** (`--fixed-clock 1 --present tick`). After a state load the
Saturn kit runs the frames that were open in its interpreter until they return (`sat_interp_resume`). A game's main
loop never returns, so a segment started from a state shows several ms per tick of "interpreter" that the play
path never pays. The report names this `resume` and counts it outside game code. Real-clock replay segments drifted
off the recording (Dragon Force ended in a different scene), so they were not used.

Dragon Force (map and battle, MAGNUS, 2026-11-25) against counted ground truth: `docs/proofs/2026-11-24-nativiser-report/`.

**Every guest thread (Xbox 360, `--console xbox360`, 2026-11-25).** A kit with no game-thread sections samples every
guest thread (base `perf.c`); the report then has per-thread tables led by the **critical path** (the game thread,
`PERF_GAME`: its ms are frame time) beside the sum over threads (not frame time), and the threads busy while the game
thread waited (`port/tools/nativiser_threads.py`). Add `--stretch NAME=V0:V1` (vertical blanks), `--calls
NAME=FILE` from `XB_PROF_CALLS=FILE@BLANK` (guest calls by caller, target and host thread), `--verdicts` and
`--machine`. The sampler keeps four host callers per sample (`perf_where.c perf_callers`), so C library time is split
by caller and drawing by kit object, kit function and the driver under it. Rules added, all game-agnostic:
- an emulated vector instruction (a translator helper `xv_*`) is its own class; a helper, or code the linker kept one
  copy of for many functions (identical-code folding: one address, many objects in the map), is charged to the guest
  function running it (the stack top), never to the object the map happens to name;
- a translator helper for one CPU instruction (an FPU op), and the C library it calls, are a math helper;
- the hot set (80% of translated time) is checked against the judge's verdicts and the unjudged ones listed.
Too Human (MAGNUS, 2026-11-25): `docs/proofs/2026-11-25-nativiser-report-x360/`.

## The judge built in (`nativiser judge`, 2026-11-25)

The user, 2026-11-25: "Shouldnt the nativiser have the judge built in?" Until then an agent ran apply, dp_judge and
record by hand for each variant, and a judge runtime that changed after the last judge left a build admitting nothing
(Power Stone 2's "on" build at the 2026-11-25 merge took 0 functions until someone judged again by hand).

`py -3.12 port/tools/nativiser.py judge --game PORT_DIR (--report DIR | --funcs a,b|@FILE) [--ws JUDGE_WS]
[--transforms T,..]` (code: `port/tools/nativiser_judge.py`) does, for the hot set (a report's report.json: the
functions holding 80% of translated time in each scene; or a list):
1. **Raw C:** every hot function with no current raw verdict (Dreamcast: no PASS or FAIL row for its file in
   game.json translator_c) is judged in raw form (dp_judge --sp-input, with the RawPass memo). The verdict is for the
   report only: the port still takes raw C from translator_c's judged rows, so off stays today's build.
2. **Nativised:** with transforms (game.json native, or --transforms), each hot judged function's copy is made where it
   is missing or out of date (transforms, source sha, copy sha), and judged as built (dp_judge --native at the level natc
   compiles it; strict, then caller-visible for a strict FAIL) wherever its row has no verdict or its evidence is stale
   (why_stale: a changed judge runtime, tc_rt_inline.h, harness, level or vector count). Stale evidence is cleared and
   judged again, never left for a build to drop silently. Rows with current evidence are kept, not judged again.
   `--ws` names a judge workspace with the vectors when the game's own harness is slim (meta.json only); each judged
   function's harness folder is brought into the game's workspace where it differs, so the build's fingerprint sees the
   vectors the judge saw.
3. **Raw control:** a copy that fails is judged again in its judged raw form, byte for byte at /O1 on the same harness.
   If that fails too, the report says translator_c's PASS is stale (judged on an older harness or judge), not that the
   transform broke it. The control's verdict is kept in the row for its source sha. A control that fails is then
   translated afresh (today's translator, the same harness): a PASS there makes the work order "regenerate the
   translator_c row", a FAIL a translator fix or a rewrite. Power Stone 2's 9 such failures (2026-11-25,
   `docs/proofs/2026-11-25-judge11.md`) were rows translated before the harness gained TcOut/TcTflag exports.
   A judge row that compared nothing (0 of 0 vectors: the judge workspace's harness has none) is NOVECTORS, cannot
   judge, not a FAIL.
   Every judge run passes `--all`: without it dp_judge judges only the workspace's `matched/` functions, which is why
   the M1 job left 5 of its 39 with no verdict.
4. **Results:** `judge.json` (in `native/judge/`) and, with `--report DIR`, a section in REPORT.md and report.json
   (`nativiser report --judged judge.json` adds the same section when a report is made): per hot function PASS, FAIL or
   cannot judge with the reason (no harness, did not translate, the judge's error), failures as work orders, and the
   share of the hot set's ms per tick the passes cover.

A copy that fails is never admitted: `select` takes only a PASS with current evidence, and the build's `native` line
now gives the judge's reason (`judge verdict FAIL: compare; r0 ...`, or `not judged: run nativiser judge`).

**Consoles (one interface, `nativiser_judge.JUDGES`):** Dreamcast in full. Saturn and Xbox 360: raw C only (their
dp_judge `--all --only`; Xbox 360 `--tag nat`), with `--ws`, `--out` and optionally `--verdicts` in place of `--game`. Their
nativised form is not wired: their dp_judge translates afresh and has no `--native` (judge a given file byte for byte),
`--cl-opt` or `--caller-visible`, its rows carry no judge evidence (sha256 of the C, level, mode, vectors, fingerprint;
Xbox 360 keeps a 16-digit c_sha256), and their ports (gen_saturn, gen_xbox) have no nativiser select. The judge
self-check (one wrong function first) is not on master, so the command does not run it.

Proof on Power Stone 2 (`docs/proofs/2026-11-25-nativiser-judge.md`): from no evidence, one command (337 s on laptop2)
judged the 39, 28 PASS, and the o2,ret_switch build took 18 (M1's 16 plus two M1 never judged); replays on vs master off
and off vs master off: 0 of 15,948 frames differ; a broken copy was refused with its failing fact in the build line.

## Wait loops (`wait_loops`, Saturn, 2026-11-25)

Taxonomy row 7, the report's `wait_poll` class. Code: `port/tools/nativiser_wait.py` (detection, generation, report
section), `port/saturn/sat_wait.c` (the kit's pass skip). Switch: `game.json` `"native": ["wait_loops"]`, read by
`gen_saturn.py`; without it the generated C is byte-identical (Dragon Force: 131 of 131 files).

- **Detection reads the translated C only, no addresses from a list.** A candidate is a `do { } while` or a label with a
  backward `if (c) goto` whose body reads and has no store or call. It is taken when one pass is straight-line, its
  statements are only register and T assignments and `tc_steps`, no register is carried from one pass to the next, every
  read address is a constant or a register the loop never sets, a constant address is plain RAM by the console's memory
  map (Saturn: work RAM, not the cache-through mirror or hardware), and the exit test depends on a read. Everything else
  is refused with its reason. `py -3.12 port/tools/nativiser_wait.py scan --c-dir DIR ... [--console C] [--json OUT]`
  lists them for any console; only Saturn has the kit side, so other consoles report and refuse ("no wait primitive yet").
- **The transform keeps what the game sees.** After a pass that goes round again the loop calls `sat_wait_pass`, which
  adds the counts of the further passes that cannot reach an event (a spin at a multiple of `SAT_STEP_Q` steps, a busy
  poll at a multiple of 65,536 plain reads): the steps, the read count and the ring of last reads. The next real pass
  reaches the event at the same count from the same code point. A skip follows only a clean pass (exactly one pass's
  counts since the loop's last call, no boundary crossed), because an event can come inside a pass after its read and
  change the value that pass already took. The kit checks at run time that every address is plain RAM.
  `--wait-loops off` runs every pass in a switch-on build.
- **The report** (`nativiser.py report ... --before OLD/report.json`) shows each scene's work, game and wait_poll ms
  and the polling class before and after, each loop's passes per tick (real and skipped, from the kit's log), and raises
  a work order for a refused loop in a function at or above `--order-ms`.

Dragon Force (MAGNUS, 2026-11-25): 105 of 610 loops taken; replay of 9,307 frames with the switch on gives 0 differing
frames, 0 of 16 RAM dumps and the same sound as live. wait_poll went from 0.23 to 0.00 ms per tick (map) and from 0.31 to
0.00 ms per tick (battle). Saturn Bomberman's C: 11 of 341 taken. Proof: `docs/proofs/2026-11-25-wait-loops.md`.

## Finishing the nativiser (automation only, 2026-11-25): the current focus

The user, 2026-11-25: "Can we focus on solely automation only improvements, so time is spent finishing the nativiser,
not working on extended scope? I am happy for functions to be left alone, but noted as "the top priority for
performance"". And on its scope: "No this isnt a global rule, its just an instruction for you today until nativiser is
completed." So until the build list below is empty, performance cards build game-agnostic transforms only; what no
transform fixes is listed in the report as "Top priority for performance (left alone)" and not worked (the report's
default; `--orders on` prints work orders as before). The ledger the report uses is `LEDGER` in
`port/tools/nativiser_priority.py`; this table is built from it and from three reports: Dragon Force (MAGNUS,
fixed-clock replay from boot, `report_r` re-rendered), Too Human (MAGNUS gameplay, critical path; its report.json was not
saved, so the figures are read from its REPORT.md and a re-render needs a rerun on MAGNUS) and Power Stone 2 (M1,
laptop2, `docs/NATIVISER_M1.md`). Ms are per tick or frame on the critical path; MAGNUS and laptop2 rank only.

Wired: D the report measures its class, T the transform exists, J its copies are judged as built; - none. GameCube has
no port kit (its translator C runs only in the judge), so nothing is wired there; the PowerPC transforms are written
once for the core it shares with the Xbox 360.

| transform | taxonomy row | status | Saturn | Dreamcast | Xbox 360 | Too Human | Dragon Force (map / battle) | Power Stone 2 |
|---|---|---|---|---|---|---|---|---|
| direct_calls (T1) + call_table (T6) | Call-path overhead, hot tiny callees | direct_calls and trim_args built on Xbox 360 (2026-12-08, below); call_table designed | D | D | DT | call dispatch 4.05 (24.30 all threads, 0.101 us/call) | 0.33 / 0.19 | not measured (M2 step 0) |
| math_helpers | Math helpers | designed | D (divider) | - | D (FPU helpers) | 2.95 (fma_single; 51.03 all threads) | 0.08 / 0.00 (0.84 from a state load) | - |
| reg_summaries (T2) | Register and stack spills | Xbox 360 vector reloads built (2026-12-08, below) | D | D | DT | 2.46 | 0.00 | not measured |
| inline_accessors | Memory-access overhead | designed (Dreamcast: inline in the kit) | D | built in kit | D (runtime helpers) | 1.77 | 0.05 / 0.06 | - |
| vector_native | Math helpers (emulated VMX) | built on Xbox 360 (2026-12-08, below) | - | - | DT | 0.76 (41.03 all threads) | - | - |
| wait_loops | Idle / poll loops | built | DT | D | D | 0.44 | 0.53 / 0.76 off; 0.00 on (proven) | hand-named spin_waits |
| frame_locals (T4) | Register and stack spills (stack) | designed | D | D | - | not split | 0.17 / 0.18 | not measured |
| o2 | Build | built | - | TJ | - | - | - | 0.13 (4.9% of 2.74 ms game) |
| ret_switch, then local_returns (T3) | Internal returns | ret_switch built; T3 designed | D (none found) | DTJ / D | - | - | - | 0.04 (1.5%) |
| fpu_fold (T7) | FPU mode switches | designed | n/a | - | n/a | - | - | not measured (no class yet) |
| inline_small (T5) | Hot tiny callees | designed, only if LTCG misses | - | - | - | - | - | - |
| copy_fill | Copy / fill loops | not designed | - | - | - | no detector | no detector | no detector |
| translate | Interpreter fallback | built (translator, onboarding) | DT | - | - | - | 0.01 | - |

Prerequisite for every transform on Saturn and Xbox 360: nativised judging (their dp_judge has no `--native`, `--cl-opt`
or `--caller-visible`, rows carry no evidence, and gen_saturn / gen_xbox have no select: "The judge built in").

**Build list** (highest measured ms first, cross-console before single-console):
1. direct_calls + call_table: 4.05 (Too Human), 0.33 / 0.19 (Dragon Force); Saturn, Dreamcast, Xbox 360.
2. math_helpers, PowerPC FPU part first: 2.95 (Too Human); SH-2 divider 0.08 (Dragon Force); Xbox 360 (GameCube's core), Saturn.
3. reg_summaries: 2.46 (Too Human); Saturn, Dreamcast, Xbox 360 (after item 1: it needs direct calls).
4. inline_accessors: 1.77 (Too Human runtime helpers), 0.05 / 0.06 (Dragon Force); Saturn, Xbox 360.
5. frame_locals: 0.17 / 0.18 (Dragon Force); Saturn, Dreamcast.
6. wait_loops primitive for Xbox 360 and Dreamcast: 0.44 (Too Human); Dragon Force: switch it on (0.53 / 0.76 to 0.00).
7. o2 wired for Saturn and Xbox 360: Power Stone 2's 4.9% precedent (0.13 ms).
8. vector_native: 0.76 critical (41.03 all threads); Xbox 360 only.
9. local_returns: 0.04 precedent; Dreamcast only. Then fpu_fold, inline_small, copy_fill once a detector measures them.

**Card 1: direct_calls + call_table (M2 step 2, after step 0's call-path rank on Power Stone 2).** Recognises: a
`tc_call` with a constant target whose pick is fixed at build time (not overlay or slot RAM, not an Xbox boundary range
or import, no call hook, no setjmp/throw in the callee tree, no run-time pick switch); for T6 every code address of the
main image. Emits: a direct C call to the picked body with the counters (`prof_call`, `work_add`, `perf_push/pop`) and
every state-changing step of the call path kept at the site (Saturn: call count, 4096-call yield, save-state check,
`tc_steps`; Xbox: the thread safe point), full state published (no summaries); one flat address table in place of
`glue_of`/`find`/`find_fn`+`find_imp`; a start-up stop if a registered hook is on a direct-called address. Off:
game.json `native` without `direct_calls`/`call_table` builds today's files. Proof: judge on every changed caller
(`nativiser judge`; the callee's text is unchanged), the table checked against the old lookup for every code address
(a built-in check at start-up in a check build), one replay with 0 differing frames against off over a scene where
hooks fire (Saturn: overlay loads). Machine: laptop2 on Power Stone 2 first (Dreamcast is the console with nativised
judging), then MAGNUS on Too Human once its judging is wired. Reuse: TcGraph/TcCalls, `nativiser.py apply/select` and
state.json, `dp_judge --native`, `nativiser_judge.py`, `prof_calls.c`/`XB_PROF_CALLS`, the report's call_dispatch class.

**Card 2: math_helpers for the PowerPC FPU.** Recognises: a translator helper for one FPU instruction (`tc_ppc.c`
`fma_single` and its siblings) that saves, sets and restores the rounding mode and tests inexact on every op, as the
report charges it (math helper, with the C library under it). Emits: the same op as a native correctly rounded host
operation (`fmaf` and the like) when the guest rounding mode is round-to-nearest, keeping the FPSCR sticky bits exact
(the inexact test stays unless no code in the image reads FPSCR, found by a scan of the translated C); any other mode
takes today's helper. Off: game.json `native` without `ppc_fpu`. Proof: the hot set's judged functions that use it keep
their PASS on their vectors with it on (the Xbox 360 raw judge, `nativiser judge --console xbox360`); a check build that
runs both helpers on every op and stops on the first difference, over one replay; then one replay with 0 differing
frames. Machine: MAGNUS. Reuse: `tc_ppc.c`, the report's helper split (nativiser_threads.py), perf_split's verdicts.

**Card 3: reg_summaries (M2 T2).** Recognises: per function the registers its body reads before writing and writes
(SH: `sh4_set_r`/`sat_set_r` syncs; PowerPC: `a.r[]`/`a.f[]` sync, r14..r31, f14..f31, CR), joined over direct-called
callees to a fixpoint; an unknown, indirect, overlay, import or hooked callee, or a yield or save point in the tree,
makes it "all". Emits: around a direct call (card 1), publish only the callee tree's read set and reload only its write
set. Off: `native` without `reg_summaries`. Proof: the judge's poison run (registers outside the read set random per
vector, outside the write set unchanged), so a wrong summary fails; one replay with a save and load mid-scene, 0
differing frames. Machine: laptop2 (Power Stone 2), then MAGNUS (Too Human). Reuse: `scan_c` reg_sync and `scan_ppc`
ARG_SYNC counts, TcGraph, M2 section 3 T2.

## Xbox 360: the kit's nativised copies, direct_calls and vector_native (2026-12-08)

The user, 2026-12-08, after the render thread of Pac-Man and the Ghostly Adventures 2 at 7680x2160 was measured at about 15.6 ms a frame
(game code 6.4, the call path 1.7, the kit's Direct3D layers 3.8): "Start the nativiser work". ReXGlue (github.com/rexglue/rexglue-sdk, an
Xbox 360 recompiler) was read for reference: it emits a plain C++ call for every resolved `bl` and a per-instruction fast or exact choice
for the float vector ops; no code was taken.

The Xbox port form is not judged as built (TC_PORT, xv_simd.h), so its third codebase is a build product of gen_xbox.py, not a workspace
folder with verdicts: `targets/xbox360_ppc/port/tools/xb_native.py` writes `OUT/native/nfn_ADDR.c` from `gen/fn_ADDR.c` for the transforms
`port/games/<game>/game.json` "native" lists, and the build compiles the copies in place of gen/ (their own object names, so off relinks
the old objects). Off (no "native", or `XB_NATIVE=0` for one build) builds exactly today's files and tables.

**direct_calls:** a constant call `tc_call(0xADDRu,&a)` / `tc_callf` to a translated function outside the library ranges becomes
`tc_dcall(xd_ADDR,&a)`; tables.c's `xd_ADDR` is the function's `xb_fn_table` row. `tc_dcall` (xb_call.c) runs tc_call's own hooks,
bookkeeping (thread safe point, call stack, frame walk, touched list, counters) and glue; only the flat index's load (often a cache miss in a
64 MB index) and the range tests go. Calls through a register, to imports and to library entries are unchanged. Run time: `XB_DCALL=0`
sends every one through the lookup; `XB_DCALL_CHECK=1` looks each one up as well and stops on a different row.

- pmga2: 47,360 of the 48,196 constant call sites in 16,152 functions made direct.
- Proof: the route from boot into Gotta Bounce with `XB_DCALL_CHECK=1` (18,840 frames: menus, hub, world map, level): 2,004,030,793 direct
  calls checked, 0 differ from the lookup; the route's pictures as before.
- Gain, headless, real clock, the user's settings at 7680x2160, the same build with `XB_DCALL=0` against on: standing 66.9 to 69.1 frames a
  second, walking 70.6 to 72.7 (about 0.5 ms of the 14.9 ms frame; one pair of runs).

Next for the call path (sized 2026-12-08): each call still fills a TcArgs (eight `rd64` stack words), saves the caller's live vector
registers to the thread's `tc_vr` and reloads them after (the hottest caller, fn_82195330: 775 saves and 684 reloads around 41 calls), and
pays tc_call_inner's bookkeeping and the glue. 5,541 of the 16,152 functions have call trees that never touch a vector register; per-register
summaries (card 3, reg_summaries) would drop the saves a callee tree cannot read and the reloads it cannot write.

**vector_native (2026-12-08):** the user chose "Native vector code" next. The cause found: `xv_ld` / `xv_st` load and store a guest vector
as four 4-byte accesses with byte swaps, and the SSE helpers (xv_simd.h) then read those 16 bytes with one load, which the store buffer
cannot forward, so each waits for the stores to reach the cache (the hot spot of the 4x4 matrix product fn_820c1538, 0.73 ms a frame).
`targets/xbox360_ppc/port/tools/xb_vnative.py` gives the copies' scalar-only helpers an SSE body with the same 16 bytes out: ld, st (one
16-byte access and a byte swap), ldv / stv (the `tc_vr` saves), vand, vor, vxor, vandc, vsel, vspltw, vmrghw, vmrglw (bit and word moves),
and vaddfp, vsubfp, vmulfp (one IEEE single operation per word on operands and results flushed as the scalar body does; a word with a NaN or
infinite operand sends the whole vector to the scalar body). The scalar body stays as `xv_NAME_s`: `XB_VMX_SCALAR=1` uses it, `XB_VMX_CHECK=1`
runs both and counts differences under "NAME(native)", and `XB_VNATIVE_OFF=MASK` (hex, bit per helper in xb_vnative.py's order) sends chosen
helpers back to it. 1,636 of the 16,152 copies change.

- Unit test: each helper against its scalar body on 20,000,000 random and edge-case operand sets (denormals, signed zeros, infinities,
  NaNs, the largest and smallest normals) from three copies' own helper sections: 0 differ.
- Proof: the route with `XB_VMX_CHECK=1` (boot to the level, 18,400 frames): 14,182,218,734 helper results checked, 0 differ (4.38 billion
  native loads, 2.29 billion vaddfp, 1.57 billion vmulfp, 1.22 billion vor, 0.74 billion vspltw among them); pictures as before.
- The route's hub step (stick up 40 vertical blanks, then B at the world-map console) at real clock sometimes stopped short of the console's
  prompt, with and without vector_native (5 of 10 on, 1 of 7 off), and never with `--fixed-clock 1` (4 of 4, on and off); the route now holds
  the stick 56 blanks.
- Gain, headless, real clock, 7680x2160, against the direct_calls-only build of the same day, runs alternated, the runs that reached the level:
  on standing 71.9 / 62.2 / 59.5, walking 76.1 / 55.2 / 62.6; off standing 58.4 / 49.1 / 49.4 / 55.2, walking 59.7 / 51.0 / 53.6 / 56.7.
  Median on 62.2 / 62.6, off 52.3 / 55.2. The machine's own load moved the same build by 10 frames a second between runs that day (direct
  calls alone measured 69 that morning), so this says faster, not by how much; a sampling profile per frame is the better measure.

**reg_summaries, the vector reloads (2026-12-08):** the user chose "Register summaries" next.
`targets/xbox360_ppc/port/tools/xb_regsum.py` computes, from the copies' C at build time, W(F): the `tc_vr` slots F and its whole call tree
may store, or every slot when the tree calls through a register, calls anything but a translated function outside the library ranges, a
game rewrite, setjmp / longjmp, or names tc_vr. After a constant call to T, a reload `vK=xv_ldv(K)` is skipped when K is not in W(T) and the
straight-line stores just before the call hold `xv_stv(K, vK)` itself (the optimiser sometimes stores `xv_ldv(K)` instead and leaves the
local stale; those keep their reload). The skipped reloads stay in the copy under `if(xb_rsum!=1)`: `XB_RSUM=0` does them, `XB_RSUM_CHECK=1`
compares the local with tc_vr after the call and counts (xb_call.c).

- pmga2: 15,426 of the 50,561 reloads in function bodies skipped (fn_82195330: 269; after its call of the matrix product only the 5 slots
  that function stores are reloaded, of 17); 9,561 of 16,152 trees reach something unseen (ALL), 5,531 store no vector at all.
- Proof: the route with `XB_RSUM_CHECK=1`, boot to the level: 811,018,024 skipped reloads checked, 0 differ; pictures as before.
- Gain: about 44,000 skipped 16-byte loads a frame over all threads, tens of microseconds; below what the day's real-clock runs could
  resolve, so not timed. The stores before a call that the callee's tree cannot read (R(T)) are the larger half and need the caller's
  flow (a slot not stored must not be read back later through tc_vr, by its own `xv_ldv` or by its caller after its return), so they are
  for the translator's vector_abi, where the blocks are, not a text rewrite.

**trim_args (2026-12-08):** the user chose "Trim call arguments" next. Every port-form call fills a TcArgs, and its eight stack words
`a.s[k]=rd64(r1+0x50..0x88)` are 8-byte guest loads with a byte swap each. Only imports (xb_import_call), the kit's library entries
(xb_lib_entry, the Direct3D layer) and the d3d command recorder read them; a direct call reaches a translated function's glue
`xg_ADDR(r, f, &r3, &f1)` (call_with's `fn->fn`), and the path between reads r, f, sp and r12 only.
`targets/xbox360_ppc/port/tools/xb_targs.py` moves those fills before each `tc_dcall` under `if(xb_targs!=1)`; `XB_TARGS=0` fills them again.
The optimiser may leave a field unfilled when an earlier fill of `a` still holds it, so a function's fills of a.s[k] move only when every
other call in it fills a.s[k] in its own run of statements, and only where `&a` appears in calls alone. The r and f fields stay: callees
take them, and they are register moves.

- pmga2: 378,880 of the 461,040 stack-word fills moved (8 a direct call).
- Proof: by the call path above (no direct call reaches a reader of a.s), and the route with `XB_DCALL_CHECK=1`: 1,999,922,183 direct calls,
  each one's row the lookup's, 0 differ; pictures as before.
- Gain: about 109,000 direct calls a frame over all threads, so about 870,000 guest loads and swaps fewer a frame, a few tenths of a
  millisecond at most split over the threads; below what the day's real-clock runs resolve, so not timed alone.

**The four together (2026-12-08, evening):** the user asked to time all four on against off. On: the build with direct_calls,
reg_summaries, trim_args and vector_native. Off: the build of that morning before any of them (the runtime's later changes are the switched
paths only). Headless, real clock, the user's settings at 7680x2160, Gotta Bounce, four pairs alternated, every run in the level
(1,959 to 2,184 draws a frame), the machine quiet (each build within 6 frames a second of itself):

| | standing, frames a second | walking |
|---|---|---|
| on | 83.7, 84.2, 81.9, 78.5 (median 82.8) | 84.3, 86.0, 89.5, 82.8 (median 85.2) |
| off | 61.3, 60.0, 60.7, 59.7 (median 60.4) | 62.8, 61.6, 63.8, 62.0 (median 62.4) |

About 16.6 to 12.1 ms a frame standing and 16.0 to 11.7 walking: 4.3 to 4.5 ms, 37%. Not split by transform (the earlier single-transform
runs were in a noisy afternoon); a profile would split it. The 120 frames a second target is 8.3 ms.

**The frame after the four (XB_PROF, 2026-12-08, standing in Gotta Bounce, the draw thread, 12.66 ms a frame under the profiler):** game
code 4.22 ms (fn_82195330 0.44, fn_820c1538 0.31, fn_82301620 0.29, xs_fma4 0.27), the kit's Direct3D layer 3.90 (data_hash 0.63,
draw_bind 0.45, gpu_draw 0.36, idx_span_vec 0.28), the call path 1.49 (tc_dcall 0.89, tc_call 0.48), descheduled 1.09 (the run at Idle
priority; at BelowNormal from then on, still 1.45 in the next profile), waiting 0.70, the write watch 0.52 (xb_mem_write_gen 0.37), the C
library 0.47. The game's own thread waits 7.4 ms of its frame: the draw thread sets the rate.

**direct_glue (2026-12-08):** the user chose "The call path's bookkeeping" next. tc_dcall's time sat on the row's load (`known->addr`,
11% of its samples), the thread variables, and its one indirect `call rax` to the glue, which every direct call shared.
`targets/xbox360_ppc/port/tools/xb_dglue.py` (last of the transforms: the others read the tc_dcall form) makes each direct call
`xd_go(0xADDRu, ROW, xg_ADDR, xd_ADDR, &a)`: xd_enter (xb_call.c, call_with's bookkeeping for a translated function), the glue called
directly, xd_leave. A target the game header names (call_hooked's hooks) or native.json rewrites keeps tc_dcall. `XB_DGLUE=0` and every
diagnostic send each call to tc_dcall; `XB_DGLUE_CHECK=1` checks each call's address, row and glue against the table and the lookup.

- pmga2: 47,346 call sites (41,576 integer, 5,770 float results); 14 hooked ones keep tc_dcall.
- Proof: the route with `XB_DGLUE_CHECK=1`: 2,070,108,904 calls checked, 0 differ; pictures as before.
- Gain: the draw thread's call path 1.49 to 1.15 ms in the profile (xd_enter 0.57, xd_leave 0.08, tc_call 0.43), its frame 12.66 to
  12.50; four alternated pairs at BelowNormal, the same build with XB_DGLUE=0 against on: standing 81.3 / 77.7 / 79.9 / 82.5 against
  80.8 / 81.0 / 84.0 / 80.6, walking 86.4 / 83.3 / 86.0 / 87.6 against 87.4 / 90.8 / 87.3 / 83.9, inside the runs' own spread. Then
  xd_enter's check path was put out of line (its report buffer had given xd_enter a 176-byte frame and seven saved registers).
- What is left in xd_enter is the bookkeeping itself: the trace ring, the call stack's frame and argument records, the touched list (a
  byte that misses), the perf test.

**vector_native: the unaligned loads (2026-12-09):** the user chose "the game code" next. In the draw thread's 4.7 ms of game code the
largest function, fn_82195330 (0.53 ms), spreads its samples thinly over its 220 KB of code, and fn_8217d898's two hot spots are cache
misses of a list walk in guest memory; fn_82301620's (0.31 ms) were all in the byte loops of `xv_ldl` / `xv_ldr` (lvlx / lvrx, the halves of
an unaligned vector load, one `rd8` and a read-modify-write of the word a byte). vector_native now gives both a native body
(`ldl` and `ldr`, appended to HELPERS so the earlier `XB_VNATIVE_OFF` bits keep their meaning: bits 15 and 16): one aligned 16-byte load of
ea's quadword, a byte shuffle (index i + (ea & 15); below 16 for ldl, from 16 less 16 for ldr, zero otherwise), the words' byte swap. The
whole quadword is read, on the page of the bytes the scalar body reads; ldr of an aligned ea reads nothing and gives zero, as the scalar.

- pmga2: 364 native copies call them.
- Proof: 20,000,000 random cases each (one in 16 aligned) against the scalar bodies, 0 differ; the route with `XB_VMX_CHECK=1`:
  518,164,634 ldl and 254,159,017 ldr results, 9,728,062,445 helper results in all, 0 differ; pictures as before.
- Gain, two alternated pairs at BelowNormal, the same build with `XB_VNATIVE_OFF=18000` against on: fn_82301620 0.32 / 0.30 to 0.10 /
  0.07 ms, the frame 13.28 / 13.28 to 12.82 / 12.95 ms, standing 75.3 / 75.3 to 78.0 / 77.2 fps, walking 82.3 / 83.1 to 86.0 / 86.9.
- `xb_prof_call` (0.15 ms in these profiles) runs only while the sampler is on.

**vector_native: the exact multiply-add inlined (2026-12-09):** the user chose "Inline the exact multiply-add" next. vmaddfp and
vnmsubfp went through xv_simd.h's `xs_fma4` (the exact a * b + c by FMA3, with its proof there), kept out of line so that its VEX code runs
only after `xs_fma_ok`, its operands passed through memory: 0.22 ms of the draw thread's frame, most of it from the 4x4 matrix product
fn_820c1538. In a native copy vector_native now puts the same body, word for word, in `xn_fma4` and calls it inline inside the same
`xs_fma_ok` branch (MSVC emits an intrinsic where it is written and does not move it above its guard); bit 17 of `XB_VNATIVE_OFF` (0x20000)
calls the out-of-line one again.

- pmga2: 295 native copies.
- Proof: 20,000,000 random and edge-case operand sets each for vmaddfp and vnmsubfp against the scalar bodies, 0 differ; the route with
  `XB_VMX_CHECK=1`: 908,527,556 vmaddfp results, 9,782,279,815 helper results in all, 0 differ.
- Gain, two alternated pairs (`XB_VNATIVE_OFF=20000` against on), the whole multiply-add path (fn_820c1538, xs_fma4 and the wrapper
  xv_vmaddfp, by the sampler's callers): 0.72 to 0.62 ms in the first pair, 0.80 to 0.83 in the second (the user's browser busy through
  it: 14.1 against 16.8 ms frames, twice the samples). About 0.1 ms: the cost moved into xv_vmaddfp itself, an out-of-line function
  that takes three vectors and returns one by value (0.11 ms off, 0.34 on). A first report here counted xs_fma4's share without
  xv_vmaddfp's and said 0.29 ms; that was wrong. The frames: 11.89 against 12.09 ms in the first pair, inside the runs' spread.

**vector_native: the SSE wrappers inlined, AVX-512 forms, a one-instruction byte swap (2026-12-09):** the user: "Keep optimizing.
Remember to implement AVX-512 optimizations wherever possible while retaining compatibility for CPUs that only have AVX2." Three changes
in `tools/xb_vnative.py`, one build:

- **The wrappers inlined.** The translator's SSE-routed wrappers (`xenontranslate/vmx.py` simd_text: xv_vmaddfp, xv_vmsum3fp, xv_vperm
  and 40 more) were plain static functions that MSVC kept out of line, taking and returning vectors through memory: the cost the
  multiply-add inlining above moved into xv_vmaddfp. In a native copy each is now `__forceinline`, with the lanes a masked one leaves to
  the scalar body and the check mode in an out-of-line `xv_NAME_m` (`wrappers_inline`; `compact_inline` for the translator's older
  one-line form). Bit 18 of `XB_VNATIVE_OFF` (0x40000) calls the wrapper as written (`xv_NAME_o`). pmga2: 1,760 wrappers in 695 copies.
- **AVX-512 forms**, used where `xb_avx512` is set (`runtime/xb_main.c`: cpuid 7 AVX-512 F, DQ, BW and VL, the OS saving the opmask and
  ZMM state, and `XB_AVX512` not 0; the run log says which). The NaN / infinity test of vaddfp, vsubfp and vmulfp becomes one
  `vfpclassps` per operand (classes 0x99: the words whose exponent is all ones), the denormal flush a `vfpclassps` 0x20 and a masked and
  that keeps only the sign. The multiply-adds get `xn_fma4_k`, the same tests in mask registers around the same FMA3 instruction. vsel
  becomes one `vpternlogd` (0xD8). Elsewhere, the SSE / AVX2 forms as before. `XB_AVX512=0` also turns off the Direct3D layer's AVX-512
  paths (`xb_d3d_hash.h` host_simd), so it is the one switch for every AVX-512 path in the exe.
- **The byte swap** of ld, st, ldl and ldr is one `pshufb` instead of two shifts, an or and two shuffles. pshufb needs SSSE3, which the
  native bodies already require: a host without SSSE3 or SSE4.1 sets `xb_vmx_mode` to 1 and `XN_OFF` sends every helper to its scalar
  body. Not switchable alone: it is the same words by construction, and the route proof covers it.

Proof:
- Standalone, 20,000,000 random and edge-case operand sets per helper against the scalar bodies, in five copies (824113c8, 820c0f08,
  820c0fe0, 8238e360, 820c1538), run with the AVX-512 forms on and off: 0 differ. That covers 36 helpers, 11 of them through the inlined
  wrappers (vperm, vmsum3fp, vslh, vsrah, vmrghb, ...).
- The route with `XB_VMX_CHECK=1`: AVX-512 forms on, 7,996,063,874 helper results, 0 differ; `XB_AVX512=0`, 7,962,132,751, 0 differ.
- **AVX2-only CPUs.** The exe was disassembled whole: 40,057 AVX-512 instructions. 40,014 sit in 571 native functions, each after a
  test of `xb_avx512` in the same function. The other 43 are in data_hash_avx512 (23, among them the only 11 instructions in the exe
  that use registers 16 to 31) and idx_span_wide (20), which run only when host_simd reports AVX-512. Everything else keeps the legacy
  SSE and VEX encodings. Not yet run on a CPU without AVX-512 (laptop2 and MAGNUS are not available to this work).

Gain:
- Standalone, ns per call on normal operands, three runs each way (spread 0.05), AVX-512 forms on against off:

  | Helper | Latency | Throughput |
  |---|---|---|
  | vmaddfp | 6.64 against 7.19 | 2.31 against 3.14 |
  | vnmsubfp | 2.13 against 2.89 | 1.60 against 1.99 |
  | vmulfp | 2.75 against 3.53 | 0.86 against 1.25 |
  | vaddfp | 2.65 against 3.50 | 1.07 against 1.37 |
  | vsel | 0.36 against 0.40 | 0.38 against 0.41 |
- On the route, two alternated triples (all on; `XB_VNATIVE_OFF=40000`; `XB_AVX512=0`), the draw thread's working time (frame minus
  descheduled and waiting, the PC preempting a BelowNormal thread):

  | Run | All on | Wrappers out of line | AVX-512 off |
  |---|---|---|---|
  | First triple | 7.84 ms | 9.43 ms | 8.93 ms |
  | Second triple | 8.80 ms | 9.38 ms | 8.89 ms |

  Inlining the wrappers is the clear part: xv_vmaddfp (0.40 / 0.37 ms) and xv_vperm_o (0.17) disappear into their callers, and the
  game code falls 0.95 and 0.54 ms. The AVX-512 forms are spread over 1,635 copies and measure 0.35 and 0.20 ms of game code plus the
  hash's 0.08, at the edge of these runs' spread; the standalone times are the firmer evidence. Frames: 9.02 to 10.40 ms (96 to 111 fps
  standing still) in all six runs, against about 12 ms before this change. Part of that drop came from a quieter PC: the Direct3D
  layer, untouched here, measured 2.0 to 2.45 ms against 3.29 in the last profile.

**The call path: a cache for calls through a register, a lean enter, fused entries (2026-12-09):** the user chose "Cut the call dispatch
cost". The draw thread's dispatch part was 1.05 to 1.31 ms a frame: tc_call 0.47 (calls through a register, half of them from one
compiler loop, fn_820b01d0, a constructor called through a pointer for each element of an array), xd_enter 0.46, xd_leave 0.07, tc_lastf
0.04, over about 120,000 guest calls a frame (735.8 million on that thread in a profiled run). Three switched changes:

- **call_cache** (`tools/xb_dglue.py`, a transform of its own; `runtime/xb_call.c` xi_resolve). Each of the copies' 9,434 calls through a
  register keeps its last target and table row in a word of its own and, while the target repeats, calls the row's glue between xd_enter
  and xd_leave: no lookup, no 0x150-byte tc_call frame, no one `call rax` for every target. A library entry, an import, a hooked target
  (call_hooked's), and every target while the direct glue is off or `XB_ICACHE=0`, stay tc_call's.
- **A lean xd_enter** (`runtime/xb_enter.h`, xb_call.c): the same stores in the same order, the rare work (the check mode, a suspend
  pending, an unlisted thread) on the old path and the sampler's counts and a first call in xd_enter_tail after. Four registers saved
  instead of six and the pushes. `XB_LEAN_ENTER=0`: the full path every call.
- **fused_entry** (`tools/xb_dglue.py`, a transform of its own): each copy's function gets xe_ADDR beside its glue, xd_enter's stores, the
  glue's own statements (r3, f1 as locals) and xd_leave's in one host function; direct_glue's 47,346 call sites call it, and tc_lastf() is
  read in place. Five host calls and returns per direct call (xd_enter, the glue, the body, xd_leave, tc_lastf) become two. The thread
  variables are xb_call.c's, exported as xb_call_* (xb_enter.h). `XB_FUSE=0`, or anything that turns off the direct glue or the lean path:
  xe_ADDR takes xd_go as before. The exe grew 1.2 MB.

Proof:
- The route with `XB_DGLUE_CHECK=1` (the cache on; each cached call's row checked against the table and the lookup in xd_enter):
  1,774,637,790 calls checked, 0 differ; 30,758,822 cache fills with a row, 8 resolutions left to tc_call.
- The fused entries, read back from all 16,146 copies that have one: each names its own address and the row tables.c gives that address,
  0 differ (`XB_DGLUE_CHECK=1` takes the old path, so it does not cover them). Fourteen route runs with them on reached the level with no
  stop.

Measured (the draw thread, the route's standing stretch; the previous build kept as xbox_run_ic1.exe: the cache and the lean path, no
fused entries):

| | Fused entries on | `XB_FUSE=0` | Previous build |
|---|---|---|---|
| Working time, three profiled pairs | 9.53, 9.03 ms | 8.81, 8.82, 8.18 ms | 9.88, 10.11, 10.52 ms |
| The call path (xe_, xg_, xd_, xi_, tc_) | 1.83, 1.66 ms | 1.99, 1.84, 1.81 ms | 1.70, 1.83, 1.84 ms |
| Frames only, no sampler: standing / walking fps | 99.5 / 115.9, 103.3 / 125.2, 108.1 / 113.4, 107.2 / 112.0 | | 102.9 / 115.5, 104.4 / 111.1, 104.4 / 110.7 |

- The cache did what it was for: tc_call fell from 0.44 to 0.51 ms to 0.17 to 0.19. The calls it carries now pay xd_enter's
  bookkeeping instead, so the dispatch part stayed about the same (1.24 and 1.26 against 1.22 and 1.37 ms).
- The fused entries took the dispatch part from 1.21 to 1.31 ms down to 0.80 and 0.83, but the work moved into xe_ (counted with the
  game's code, being in its copies): the whole call path is no smaller than the previous build's.
- Not proven: any gain in frames. The working times differ more between the exes than any of this can explain: the Direct3D layer,
  untouched, measured 0.5 ms more in every run of the previous build. Code layout and the PC swing this measure by more than these
  changes move it.
- What a call costs is not the dispatch calls but the protocol: the caller fills a TcArgs (r3 to r10, f1 to f13, sp, r12, and for a call
  through a register the eight stack words), the glue passes all 21 values to the body, whose parameters are copied to locals, and the
  bookkeeping stores a dozen words to the thread variables. The fused entry keeps all of that.
- Under the sampler every call also takes xd_enter_tail (its counts), 0.2 to 0.5 ms the play path does not have. The lean path's own
  gain is not separable there.
- The route script (scratch, drive.py) now presses the board's A again while this run's own board picture is still showing (its stored
  board picture matched at 163 and the retry never fired). Before that, 6 of 16 runs measured the board instead of the level.

**The argument handoff: live arguments, arguments by reference (2026-12-09):** the user chose "Argument handoff". On the draw thread
(weighted by a profiled run's 506 million direct calls) a direct call filled 17.88 of TcArgs' register fields whatever its target read.
The glue then loaded every parameter of the function (5 to 21) and passed them by value: for 21, seventeen stack stores at each call and
the copies to locals at the entry. Two transforms, both in `tools/xb_largs.py`:

- **live_args** (its walk in `tools/xb_targs.py` trim_args). For each function: the argument registers its behaviour can depend on
  through its whole call tree. That is a least fixed point over the direct-call graph; a call through a register, an unknown or hooked
  target, and a field read back all count as reading every field. At a direct call, a fill of a field the target does not read, whose
  value is pure (guest reads only), moves under `if(xb_largs!=1)`. Some fills always stay: r3 to r5, which xb_call_args records for the
  crash report and the HUD's hooks, and any field that some call in the function reads without filling it in its own straight-line run
  (the translator leaves out a refill while an earlier fill still holds the value). 157,970 fills move, at 18,559 call sites; on the
  draw thread that is 6.15 of the 17.88 fills a direct call.
  - `XB_LARGS=0`: every fill as before.
  - `XB_LARGS_CHECK=1`: the skipped fields get marks (a signalling NaN in the f fields), every fused entry takes its slow path, and
    that path looks for a mark in each field the target reads.
- **ref_args** (the last transform). A function with five or more parameters takes `(const u64 *xr_, const f64 *xf_)`, pointing at its
  caller's TcArgs fields, and reads the ones it uses; its glue and fused entry pass the two pointers. That covers 14,354 of 16,152
  functions. They take 47% of the draw thread's calls, at 17.8 parameters on average: about 6.5 stack stores a call fewer, and no
  loads of parameters the body never reads. A hot function's entry (xe_82195330, 19 parameters) now calls its body with `mov rcx,rdi;
  lea rdx,[rdi+40h]`. The exe shrank 4.5 MB (91.1 to 86.6). A signature cannot switch at run time: ref_args is a game.json entry, and
  without it the build makes the old form.
- A compact-form copy ends its body with `;}` on its last line. The first analysis found a body's end by a line holding `}` alone, so a
  compact body ran on into its glue; now the braces are matched (xb_largs.close). The live_args-only build (A, kept as
  xbox_run_la1.exe) predates that fix.

Proof:
- The route with `XB_LARGS_CHECK=1`: build A, 889,664,020 direct calls checked and 0 read a skipped field; the build with both
  (xbox_run_rb1.exe), 1,255,463,106 checked, 0. Both reached the level, with the route's usual pictures.
- ref_args read back: the copies were made again from the same gen/ without ref_args. The 1,798 it left alone are byte-identical. The
  14,354 it rewrote, undone by a separate script (the signature; xr_[k] to arg_r(k+3), xf_[k] to arg_f(k+1); the two calls), are
  byte-identical as well. None of those old bodies assigns a parameter or takes one's address.
- What a by-reference read sees is the value the call passed, as long as nothing writes the caller's TcArgs while the call runs. In the
  runtime, the kit, the game's files and the copies, every TcArgs pointer is const except xl_poison's, which runs in the caller's own
  window before the call; the copies' other 57,630 `&a` go to const parameters. No file but a function's own copy names any of the
  14,354 functions, so the glue and the fused entry are their only callers.

Measured: frames only, no sampler, 18 route runs in alternated rounds. Each figure is a run's mean over the level's own windows: 1,000 or
more draws a frame and no frame over 50 ms. The route's frame-timed start sometimes lands while the level is still loading (530 draws,
17,600 vertices uploaded, a 228 ms frame); 21 such windows are left out.

| Build | Walking fps | Standing fps |
|---|---|---|
| Previous (xbox_run_fe1.exe), 6 runs | 112.6 to 115.8, mean 114.0 | 101.7 to 106.3 |
| live_args only (A, xbox_run_la1.exe), 3 runs | 114.6 to 116.8, mean 115.8 | 103.6 to 104.0 |
| Both (xbox_run_rb1.exe), 6 runs | 119.0 to 121.6, mean 120.2 | 101.8 to 104.6 in 4 runs; 115.3, 115.7 in 2 |
| Both, `XB_LARGS=0`, 3 runs | 100.0, 118.3, 119.9 | 95.7, 101.5, 104.8 |

- Walking: every run of the build with both is faster than every run of the previous build: 8.77 to 8.32 ms a frame, 0.45 ms. That is
  more than the counted stores and loads predict (about 0.1 to 0.15 ms); the code it removes (4.5 MB) is a likely part of the rest.
- Most of it is ref_args. Build A's runs overlap the previous build's, and the same exe with `XB_LARGS=0` walks at 118 to 120 in two of
  its three runs, so live_args' own gain (estimated at 0.05 to 0.1 ms) is not proven.
- Standing: no gain shown. The two runs at 115 reached the level after one press of the board's A, not eight to ten, so they measured
  another moment of the scene. The four runs whose route matched stand where the previous build does. Standing sits at about 103 fps in
  every build here: something other than the call protocol limits it.
- Correction (the profile below): the "walking" stretch of these runs, and of the route's runs before them, was the tutorial card, with
  the game paused behind it. Timed again with the route walking in play (three alternated pairs, the level's own windows): walking
  114.2, 117.3, 119.5 fps against the previous build's 109.4, 111.3, 112.4 (0.46 ms a frame); standing 104.5, 108.2, 108.9 against
  103.4, 105.4, 105.7, a smaller gain inside the spread. The gain in play holds; the 120 on the card was not play.

**The standing stretch profiled: what limits real play (2026-12-09):** the user chose "Profile the standing stretch". The current exe
(xbox_run_rb1.exe), 7680x2160, sampled with `--perf-sample 1000` and `4000`.

- **The route measured the wrong screen.** The tutorial card comes up at the end of the standing stretch, with a 0.7 s frame, and stays up:
  every "walking" figure was the paused card (1,413 draws a frame), not play. The route (scratch drive.py) now presses Continue on the
  card and then walks, with the score and the ghosts on screen. Real play on the current exe, frames only, the level's own windows:
  standing 104.5 to 108.9 fps, walking 114.2 to 119.5, single windows 100 to 131 as the view changes. Play is not at a stable 120 yet.
- **Standing starts during the level's background loading.** Thread 2 (a game worker) is busy about half of each frame until about
  vertical blank 15,000 to 16,000 and again while walking. Standing's first windows include the end of the load (530 draws, 17,600
  vertices uploaded, frames over 200 ms); those are left out of the timing.
- **The frame is the draw thread's work.** It never waits for the display or the GPU. Sampled every 4 ms (the run slows to about 98 fps
  standing, 108 walking):

  | Part of the draw thread's frame | Standing | Walking |
  |---|---|---|
  | Game code (the copies) | 4.83 ms | 4.34 ms |
  | Direct3D layer | 2.46 ms | 2.56 ms |
  | Call path (xd_, tc_; xd_enter_tail is the sampler's own counting) | 0.74 ms | 0.73 ms |
  | Library (memset and memcpy: YmmLoop, Set...) | 0.60 ms | 0.60 ms |
  | Runtime (xb_mem_write_gen, ppc_ helpers) | 0.47 ms | 0.47 ms |
  | Waiting in the game's NtWaitForMultipleObjectsEx (fn_822f5d18), for thread 2's work | 0.61 ms | 0.02 ms |
  | Frame | 10.20 ms | 9.26 ms |

  Standing costs 0.94 ms more: 0.61 of waiting for the worker, which is busier there, and 0.49 of game code (a fuller view: 1,364 to
  1,412 draws a frame against 1,051 to 1,332 walking). The top game functions are the same in both: fn_82195330 0.40 to 0.46 ms,
  fn_820c1538 0.27 to 0.36, fn_820b01d0 0.26 to 0.29, fn_821b27d8, fn_820c1198.
- **Ruled out:** CPU affinity (the test exes may use all 32 logical processors; Process Lasso pins `xbox_run.exe` itself to 0 to 15, the
  cache-stacked half, and never restrained it); memory trimming (no SmartTrim, 69 GB free, the kit never decommits); disk page reads (0
  while playing); the game's page faults (about 405 a second walking); interrupt and deferred-procedure time (0.03 to 0.09%); the
  reserve's write watch (`XB_HASH_KEPT=0` hashes everything again and walks slower, 105 and 106 against 110 and 114).
- **A sampler artifact.** At 1 ms the draw thread looked descheduled 0.85 ms a frame, and 43% of the time together with thread 2: at 4
  ms that is 0.20 ms and 2%. The sampler suspends every thread each tick, and its "busy" flag covers the whole interval while the
  place is one instant, so a thread that waits often (thread 2) is misfiled as descheduled at any rate. 1 ms profiles overstate
  descheduled time; read it at 4 ms.
- **Not followed up:** one run with the sampler and `XB_HASH_KEPT=0` hung at boot (no processor time, after the device was made); the
  same switch without the sampler boots and plays.

### The Direct3D layer on its own thread (`XB_GQ`, 2026-12-09)

The standing stretch above puts 2.46 ms of the draw thread's frame in the Direct3D layer. `XB_GQ=1` moves both of its halves to a thread
of its own: the game's thread keeps every write the game can see and queues the rest. On by default for pmga2 (`XB_GQ=0` turns it off). What moves, how it is kept exact
and the proof (the game sees the same writes, the Direct3D thread reads only what is sent, nothing it reads late has changed):
`docs/proofs/2026-12-09-x360-d3d-thread.md`.

## Decisions (the user, 2026-11-24)

The three open questions below were answered on 2026-11-24, with two more decisions the same day:

1. **Full optimisation, with whole-program optimisation.** Nativised C compiles at `/O2` with `/GL` and links with
   `/LTCG`; it is judged at `/O2` on the oracle's vectors (`dp_judge.py --native DIR --cl-opt /O2`). The user: "Yes full
   optimization. That would allow the compiler to fix a lot of our problems". So the compiler's gain is measured first,
   alone, before any transform is written by hand.
2. **Judged only on what the caller can see.** Stack slots may become locals: `dp_judge.py --caller-visible`
   (`core/compare.caller_visible_lo`) treats the whole stack below the entry r15 as the function's own; memory under
   the stack, named globals, calls (targets, arguments, call snapshots), the exit registers and the return value are
   compared as before. The user: "Yes". A copy is judged strict first; the caller-visible rule is used only for those
   that need it, and `native/state.json` records which.
3. **Work orders are triggered by milliseconds against the 60 fps bar (16.67 ms), not by a percentage.** The user: "Yes
   milliseconds".
4. **Readable C is not a required stage;** it is made on demand for functions picked for rewrite.
5. **The bar is 60 fps** and covers existing games too (`docs/RUNTIME_TARGET.md`); 144 fps is the later aim.

Standing direction (the same day): automation is game-agnostic (console-wide or cross-console); a hand-coded transform
for one game's function is never automation, it becomes a work order. Highest measured cost first, automation first.
Raw C and readable C stay the judged record; nativised C is a third, generated codebase (`decomp/main/native/`), every
transform switchable, off = identical.

## Open questions for the user (answered: see Decisions)

1. Nativised C is compiled at `/O2` with LTCG and judged on the oracle's vectors at that level, not at the judge's
   `/O1`. Acceptable, given every transform is switchable and proven by replay?
2. Frame promotion changes what a function writes to its own stack below its entry r15. The judge compares the write
   set today; should nativised code be judged on the caller-visible writes only?
3. Work-order threshold: 2% of the heavy scene's tick, or a fixed ms figure against the 60 fps bar?
