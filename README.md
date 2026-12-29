# CpuBottleneckFix.asi

An ASI plugin for [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) that

* **helps games that are limited by one busy CPU thread** (the "CPU fix", toggle with a hotkey), and
* shows an **FPS / latency overlay** (toggle with a hotkey) that also tells you whether the CPU or the GPU is the limit.

Hooks exist for Direct3D 8, 9, 10, 11, 12, OpenGL and Vulkan. **What has actually been confirmed on real
Windows 11 runs:** frame counting through DXGI (a Direct3D 11 game and a Direct3D 12 game). The Direct3D 9,
OpenGL and Vulkan hooks install without errors but have not yet counted a frame in a real game, and Direct3D 8
has not been run at all. One game (Onimusha: Way of the Sword) installed the hooks but counted no frames; the
cause is not known. 32-bit and 64-bit builds included.

## Install

1. Install Ultimate ASI Loader in the game folder (any of its supported DLL names, e.g. `dinput8.dll`).
2. Copy the build **that matches the game's bitness** into the game folder (or its `scripts` / `plugins` folder):
   `x86\CpuBottleneckFix.asi` for 32-bit games, `x64\CpuBottleneckFix.asi` for 64-bit games.
3. Copy `CpuBottleneckFix.ini` next to it. Start the game.

Hotkeys (work only while the game window has the focus; change them in the ini):

| Key | Action |
|---|---|
| `Ctrl+F9` | overlay on / off |
| `Ctrl+F10` | CPU fix on / off (a short message confirms it, even when the overlay is hidden) |
| `Ctrl+F11` | frame-latency control on / off (Direct3D 11 games, see *Syncing the CPU with the GPU*) |
| `Ctrl+F12` | start / cancel the in-game A/B test of the CPU fix (see *Is the fix doing anything?*) |

Uninstall: delete the `.asi` and `.ini`.

## What the overlay shows

```
FPS: 143   1% low: 98
Latency: 6.98 ms (max 9.4)
Present wait: 1.20 ms
CPU: 31%  busiest thread: 96%
Limit: CPU (one thread maxed)
API: DXGI (D3D10/11/12)
CPU fix: ON  (3 threads tuned)
```

* **Latency** is *frame time*: the time between two presented frames (and the worst frame of the last second).
  It is **not** input-to-photon latency; that cannot be measured by software alone.
* **Present wait** is how long the game sits inside its Present call, waiting for the GPU or vsync.
* **Limit** is a heuristic: lots of Present wait means GPU / vsync-bound; a thread near 100 % of one core with
  little Present wait means CPU-bound. Treat it as a hint.

## What the CPU fix does (and does not)

While it is ON the plugin, all of it reversible (toggle OFF restores the original values):

1. asks Windows for a finer timer (0.5 ms) so sleeps and waits are accurate, which steadies frame pacing;
2. opts the game out of power throttling (EcoQoS); switching the fix off puts back the state the process had before;
3. lets the game use every logical CPU: if something restricted its CPU affinity (a launcher, a shortcut, a tool),
   the restriction is lifted while the fix is on and put back when it is off (`UseAllCpus`); optionally it also
   widens threads the game pinned to fewer CPUs (`WidenThreadAffinity`, off by default);
4. raises the process priority class to *Above normal* (never lowers anything, never uses Realtime);
5. gives the thread that calls Present and the process's main thread a slightly higher priority and their own
   physical core as *ideal processor* (a hint, not a hard pin). On CPUs with fast and slow cores it prefers the
   fast ones; it avoids core 0. Threads the game set to a non-default priority are left alone, and background
   worker threads are never given a priority boost;
6. registers the presenting thread with the Windows multimedia scheduler ("Games" task).

**Measured results (real runs, CPU fix switched on and off in the same scene):** Assassin's Creed IV
85.4 fps on vs 84.3 fps off (+1.3 %, spread of +-7 to +-19 fps): no measurable effect. Cyberpunk 2077 111.6 fps on
vs 114.0 fps off: analysed with the regression described below, the fix **raised** frame time by 2.2 % (95 %
confidence interval +0.7 % to +3.8 %). That comparison came from 16 uncontrolled 5-second samples, so treat it as
an indication that the fix slightly hurts there, not as proof; the in-game A/B test exists to settle that
properly. In neither game did the fix help, so the CPU fix is **off by default** (`Enabled=0` in `[CpuFix]`).

**Honest expectations:** this improves *scheduling*. It cannot make a game's own code faster, so if a game is
bound by its own single-threaded logic the gain is small. Gains are largest on systems with background load,
power-saving settings or hybrid cores, and sometimes there is no visible change. Use the hotkey and the overlay
to compare ON and OFF on your system.

## What changed in 1.1 - 1.9 (driven by real-world logs)

* **1.9.2** Investigation of "Waiting for frames" (`INVESTIGATION.md`): reproduced with real MinHook that a hooker
  installed earlier, which re-writes its jump around each call, undoes the plugin's hook after one frame. The log now
  says before hooking whether a function is already patched and into which module that patch leads.
* **1.9.1** A second interception layer patches the swap chain's method table, which keeps counting frames when the
  code hook has been undone. Also: a tamper notice on the overlay, the DLLs loaded since start-up when a hook is
  changed, a corrected `Present1` log message, and memory latency taken as the minimum of three runs.
* **1.9** Cache and memory report in the log, and an optional memory-latency measurement (see *Cache and memory*).
  Requested as "3D V-Cache on any Intel CPU" plus `UnifiedMemory` / `UnifiedMemoryLatency` options; none of that can
  be done in software, so the plugin reports and measures the real thing instead of adding settings that do nothing.
* **1.8** The A/B sweep (`Ctrl+Shift+F12`) and per-block logging. The first live A/B log (Cyberpunk: fix
  **hurts** by 3.3 %) raised the question *which part* costs frames, and it also exposed two mistakes of mine:
  the log line `A/B test started (it was ON)` printed the state after the first block had already switched the
  fix on (the fix was off), and the swap-chain diagnostic compared the vtable entry against MinHook's trampoline
  instead of the hooked function's real address, so it could never report "same" and showed `?` for the module.
  Both are fixed. The earlier "DIFFERENT from hooked code" wording was partly an artifact of that second bug; the
  separate `note: ... is provided by <module> (game folder), not by Windows` lines never used it and stand.
  The orchestration of the test now lives in a header-only controller tested against a fake game
  (`tests/test_controller.cpp`): parts change only while the fix is off, and every exit restores the fix.
* **1.7** The in-game A/B test (`Ctrl+F12`): balanced ON/OFF blocks, a drift-corrected regression and a 95 %
  confidence interval, with the fix left ON, switched OFF or restored according to the result. Checked against
  numpy/scipy to 1e-9, calibrated by simulation (error rates above), and sanity-checked on your real logs, which
  also exposed and fixed a flaw: frame-capped blocks must be excluded from the fit, not merely refused when
  they are the majority (before the fix a mixed capped / CPU-bound AC4 session was reported as "helps -19 %").
* **1.6.2** A manual + clang-tidy/Clang-Static-Analyzer bug hunt (see `BUGHUNT.md`) found and fixed a real bug:
  with `WidenThreadAffinity=1`, a thread re-narrowed after being widened could have its saved original affinity
  mask silently overwritten, so the CPU fix would restore the wrong mask on shutdown. Not triggered by default
  (`WidenThreadAffinity` is off). Also fixed: clang-tidy's default invocation had been silently skipping 10 of
  14 source files for lack of the right include paths; it now covers all of them.
* **1.6.1** The log says whether each hooked swap-chain function is Windows' own code or provided by another
  injected tool (`hooked ... (in X, Windows folder | game folder)` and a `note:` line). The first-call message no
  longer calls a normal "another tool sits in front" situation DIFFERENT. The shipped CpuFix default is off.
* **1.6** `UseAllCpus` (lift a restricted process affinity, restored when the fix is off), optional
  `WidenThreadAffinity`, an overlay line and log line that show which threads are pinned, and the power plan's
  CPU limits (min/max processor state, core parking, boost mode) in the system summary. The power-setting GUIDs
  were checked against Microsoft's documentation and are unit-tested.
* **1.5** A bug-first review of the whole source (method: oh-my-hermes `omh-code-review`) found and fixed:
  the loaded-DLL list was written at the first stats line instead of after 20 s (absolute clock); switching the
  CPU fix off reset power throttling to the system default instead of the original state; the `LIMIT:` line
  counted samples as seconds; bad hotkeys in the ini were silently replaced because the log did not exist yet.
  The thread-selection policy moved into a pure, unit-tested module. New: sync information on the overlay and in
  the log, optional frame-latency control (`Ctrl+F11`), HAGS state in the system summary.
* **1.4** Diagnostics for "hooks installed but no frames": the log records the first Present calls in detail,
  re-checks every hook every 2 s (intact / restored to the original / another hook on top), shows whether the
  game process is busy or idle in the no-frames line, and lists the loaded DLL names once after 20 s. The plugin
  also watches the swap chains the game really creates (`CreateSwapChain*`) and hooks their Present code if it
  differs from the throw-away device's. All hooked COM vtable slots are verified against the compiler's view of
  the mingw-w64 headers (`tests/verify_vtable_slots.py`).
* **1.3** When no frames are measured, the log line now says why: how many Present calls the hooks saw, how
  many the frame clock ignored or rejected, and whether the clock moved forward. A presenter that stopped
  presenting is no longer treated as the render thread. A frame-generation pacer thread
  (`nv.sl.dlss_g...`) that presents frames is left alone instead of being tuned.
* **1.2** The "render thread" is only tuned if the same thread has been presenting frames for 5 s. Engines with a
  job system (e.g. Cyberpunk 2077) and frame generation present from a different thread every frame; v1.1 kept
  re-tuning a random worker thread there.
* **1.2** When the overlay is hidden and `Log=0` the plugin no longer measures every thread: it keeps the two
  critical threads tuned and rescans once a minute. (v1.1 measured everything once a second, about 3 % of one
  core, mostly kernel time spent walking the system thread list.) With the overlay or log on, sampling is now
  every 2 s by default.
* **1.2** With `Log=1` the log starts with a system summary: CPU model, RAM, Windows build, power plan, Game
  Mode, memory integrity (HVCI) and virtualization-based security. It stays in the local log file.
* **1.2** The overlay notes when a frame-generation module (DLSS-G, FSR 3) is loaded, because the shown FPS
  then includes generated frames.
* **1.1** Only the presenting thread and the main thread are tuned (`HotThreads` became `TuneWorkerThreads`,
  default 0). `LIMIT:` and `HITCH:` log lines name the busiest threads with their name, module and kernel share.
  The 5-second stats line no longer repeats stale numbers while the game is paused.

See `CPU-BOTTLENECK-GUIDE.md` for how to read these lines and what to do about them.

## Limits you should know about

* **Do not use with games that have anti-cheat** (EasyAntiCheat, BattlEye, Vanguard, VAC-secured servers, ...).
  Hooking and ASI loaders can get you flagged or banned. Single-player use only.
* The overlay is a separate click-through window on top of the game. It appears in windowed, borderless and
  most modern fullscreen modes, but **not over true exclusive fullscreen** (some older D3D9 / D3D8 / OpenGL games).
  The FPS numbers are still collected and appear in `CpuBottleneckFix.log` if you set `Log=1`.
* **Frame generation** (DLSS-G / FSR 3 / Lossless Scaling style) makes the overlay show *displayed* frames, which
  can be 2-4x the rate at which the game itself runs. The *Limit* hint is unreliable while it is active.
* DirectDraw and software-rendered games are not supported (no frame counter). The CPU fix still works for them.
* Games that already pin their own threads or set their own timer/priority may leave less for the fix to do.
* The plugin creates a throwaway D3D device once at start-up to find the present functions (the same technique as
  the Ultimate ASI Loader `FrameLimiter` demo). If a game is *already* running in exclusive fullscreen when the
  plugin starts, that can occasionally disturb it; start the plugin with the game, as the loader normally does.

## Cache and memory: what software can and cannot do

**Cannot, and the plugin deliberately has no setting for it:**

* *Add cache.* A bigger L3 or AMD's 3D V-Cache is physical silicon (an extra stacked memory die). No plugin, driver
  or layer can give an Intel CPU more cache, or "make 3D V-Cache work" on it.
* *Change memory latency.* It is set by the memory modules, their timings and the CPU's memory controller, i.e. by
  hardware and BIOS settings.
* *"Unified memory".* That is a hardware design in which CPU and GPU share one pool of memory (consoles, Apple
  silicon, AMD APUs). A PC with a separate graphics card has no switch for it. Options with names like
  `UnifiedMemory` or `UnifiedMemoryLatency` would do nothing, so none exist.

**Can:** show what the machine really has, because a game thread that is 100 % busy is often waiting for memory.
With `Log=1` the log starts with `system:` lines for

* the CPU caches: `cache: L1 data 32 KB x8 ...; L3 12 MB x1 (8 logical CPUs each)`, plus a note when the CPU has
  several L3 domains, or domains of different sizes;
* the installed memory read from the firmware: size, type (DDR4/DDR5), the speed each module is *rated* for and the
  speed it is *running at*, with a note when it runs below its rating, at a standard JEDEC speed (where an XMP / EXPO
  profile in the BIOS would raise it), or when modules run at different speeds.

`[Diagnostics] MeasureMemoryLatency=1` (needs `Log=1`, off by default) also **measures** the latency of L1, L2, L3 and RAM
for about 1-2 seconds at start-up on a separate thread (up to 64-256 MB temporarily, never more than an eighth of
the free RAM). It walks a randomly shuffled chain of dependent loads, so the CPU cannot hide the delay; the RAM
figure therefore includes address-translation misses and is the cost of scattered data, not the datasheet number.

How it was checked: the firmware parser is compared field by field against `dmidecode`
(`tests/check_smbios_vs_dmidecode.py`) and survives 20,000 corrupted tables under the sanitizers; the benchmark
reproduces the real cache boundaries of the (virtualised) machine it was developed on. It has **not** yet run on
real Windows hardware: reading the cache records and the firmware table through Windows is the untested part.

## Is the fix doing anything? Test it in game (`Ctrl+F12`)

Whether a scheduling tweak helps depends on the game and even on the scene, so the plugin can measure it instead
of guessing. Stand in one **steady** scene (no loading, no menus), press `Ctrl+F12`, and keep playing for about
2.4 minutes. The plugin switches the CPU fix on and off in 12 blocks of 12 seconds in a balanced order
(ON OFF OFF ON ON OFF OFF ON ...), measures every block's frame time, fits
`frame time = a + b * time + c * fix` (the middle term absorbs a scene that slowly gets easier or harder) and
reports `c` with a 95 % confidence interval:

* **helps** (frame time measurably lower): the fix is left ON;
* **hurts** (measurably higher): the fix is switched OFF;
* **no measurable effect** (any effect is smaller than 3 %), **inconclusive** (too noisy, too few steady blocks,
  or the game is held back by a frame cap, vsync or the GPU): the state from before the test is restored.

Blocks with a hitch (a frame over 100 ms), an unstable scene or a frame cap are left out. Press `Ctrl+F12` again
to cancel; the original state is always restored, also if the game stops presenting frames.

What the test can and cannot do, measured by simulation (`tests/test_ab.cpp`, `tests/ab_calibration.cpp`):

| Situation | Result |
|---|---|
| no real effect | wrongly says "helps" or "hurts" in about 5 % of runs (2.5 % each way): a 95 % interval is wrong 1 time in 20 |
| real 5 % change in frame time | detected in about 99 % of runs, never in the wrong direction |
| real 2 % change | detected in only about half of the runs: small effects are not reliably found |
| scene drifting by 4 % during the test | still about 5 % false alarms (linear drift is absorbed) |
| a quarter of the blocks frame-capped | still about 4 % false alarms (capped blocks are excluded) |

So: a "helps" or "hurts" can be wrong one time in twenty, and "no measurable effect" means "smaller than about
3 %", not "exactly zero". Run it twice if the answer matters. It cannot create a speed-up; it only tells you, on
your system and in your scene, whether the fix is worth keeping.

### Which part of the fix is the problem? The sweep (`Ctrl+Shift+F12`)

The fix has seven independent parts: timer resolution, power-throttling opt-out, process priority, all-CPU
affinity, thread priority, thread core placement and MMCSS. The sweep runs the test above once per part (each part
on its own against everything off; parts that are switched off in the ini are skipped), about 2.4 minutes each and
up to 17 minutes in total, in one steady scene. At the end the overlay shows one line per part, for example
`thread priority: -3.1% (-4.4 to -1.8), helps`, and the log contains a `sweep recommendation:` block: ready-made
`[CpuFix]` lines in which every part that did not measurably help is switched off, and `Enabled=0` when nothing
helped. The fix is put back exactly as it was found, also if you cancel (`Ctrl+Shift+F12` again) or the game
stops presenting frames. Every block's measurement, and the reason for any block that was left out, is written to
the log (`A/B block 5/12 [timer resolution]: fix ON, 9.12 ms, used`), so the result can be checked by hand.

The same caveats apply per part: about 1 in 20 verdicts on a part with no real effect can be wrong, and seven
parts mean seven chances, so treat a lone "helps" or "hurts" among otherwise empty results as a hint to repeat the
test, not as a certainty.

## Using all CPU cores: what can and cannot be forced

* **Can:** make sure the game is *allowed* to run on every logical CPU, and (opt-in) unpin threads the game pinned.
* **Cannot:** make a game *use* more threads. How a game splits its work across threads is decided by its own code;
  one thread's work cannot be divided from outside. If the game's main thread is the limit, the other cores
  stay idle however many are allowed. In the recorded sessions the game was already allowed all 8 CPUs (the one
  exception was restricted to 7), and while CPU-bound it already used 2.3-5.0 cores' worth of work with one
  thread at about 100 %.
* **Also visible:** with `Log=1` the log lists the power plan's CPU limits (minimum / maximum processor state,
  core parking, boost mode) and warns when the plan caps or parks the CPU; see the guide for how to change them.

## Syncing the CPU with the GPU

The numbers from real sessions (three recordings, 432 samples) show the GPU waiting for the CPU in most
samples (66-94 %), and the CPU waiting for the GPU or vsync in only 1-14 %. In that situation nothing about
synchronisation can raise the frame rate, because the GPU is the one that has nothing to do. What the plugin can
do is make the synchronisation **visible** and, for Direct3D 11 games, **tighter**:

* The overlay and the log show what Present asks for (vsync interval, tearing allowed), the swap chain model
  (flip or blit, number of buffers) and, for Direct3D 11, how many frames the CPU may queue ahead.
* `[Sync]` / `Ctrl+F11` caps that queue (default 1 frame). Effect: lower input latency and less CPU run-ahead.
  Cost: with a GPU-bound game it can lose a few percent of FPS. It is off by default and the game's own value
  is restored when it is switched off. It does nothing for Direct3D 12 (those games manage their own queue).
* With `Log=1` the system summary lists whether hardware GPU scheduling (HAGS) is on; that Windows setting
  decides whether the CPU or the GPU schedules GPU work, and is worth testing both ways.

## Testing status (please read)

Verified on the build machine: compiles without warnings for x86 and x64 (GCC 13 mingw-w64,
`-Wall -Wextra -Wshadow -Wformat=2`); `cppcheck` clean; every hooked COM vtable slot checked against the
headers (`tests/verify_vtable_slots.py`); 9,434 unit checks (235 for frame timing, hotkeys, classifier, thread-selection policy,
affinity rules, power-setting GUIDs and the sweep's recommendations; 444 for the A/B statistics and runner; 241
for the controller against a fake game; 8,514 for the cache / memory / latency reports, most of them from 20,000
corrupted firmware tables) pass under AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer; binaries import only
Windows system DLLs and export exactly `InitializeASI`.

Verified on real hardware (Windows 11 24H2, Intel Core i7-9700K, several logged sessions): the
plugin loads, installs hooks, counts frames through DXGI, toggles the CPU fix and the overlay, and restores
settings. **Not verified:** frame counting through Direct3D 8/9, OpenGL and Vulkan; the frame-latency control
(1.5), the affinity widening and the power-plan reading (1.6): none has run on real hardware yet; the A/B sweep (1.8) has not run live (the single A/B test has, once); the plugin under anti-tamper layers or other injectors.
`tests/wine/harness.cpp` is a small fake game you can build and run to check a system quickly.

## Other tools in the render path

Overlays and wrappers (ReShade, RivaTuner/RTSS, Special K, OptiScaler-style injectors, Steam/Discord overlays, a
`d3d11.dll` or `dxgi.dll` dropped into the game folder, ...) hook the same Present calls. With `Log=1` the
`hooked ... (in <module>, <where>)` lines show whether the code the plugin hooked belongs to Windows or to such a
tool, and a `note:` line names it. Everything that hooks Present runs on the game's render thread, which is
exactly the thread that limits many CPU-bound games, so each extra hook costs a little frame time there.

## Troubleshooting

* **Overlay stays on *Waiting for frames*** while the game runs: another tool's hook can undo the plugin's (see
  `INVESTIGATION.md`). With `Log=1`, look for `note: ... was ALREADY patched by another tool ... leads into <module>`.
  If that is RivaTuner (`RTSSHooks`), close it, or in RTSS enable *Use Microsoft Detours API hooking* for the game,
  and compare. Since 1.9.1 the plugin also patches the swap chain's method table (Direct3D 10/11/12), which such
  tools do not undo.

* Overlay says *Waiting for frames... No graphics API detected*: the game uses an API that is not hooked (see
  limits) or hasn't created its device yet.
* Overlay says *Waiting for frames... Hooked: DXGI* (or another API) and never shows numbers: the hooks are
  installed but no frame was measured. Set `Log=1`; the `stats: no frames yet ... |` line lists the counters
  that show where it stops. Something in the process that changes how the game runs or reports hardware
  (anti-tamper layers, other injectors, hypervisor tools) can prevent hooks from working.
* No overlay in fullscreen: switch the game to borderless / windowed.
* Hotkeys do nothing: another program may own that combination; change it in the ini. They only work while the
  game window has the focus.
* Set `Log=1` in the ini: the log lists every hook installed, every thread tuned and one stats line every 5 s.

## Build

Needs mingw-w64 (`g++-mingw-w64-i686-win32`, `g++-mingw-w64-x86-64-win32`).

```
make          # build/x86/CpuBottleneckFix.asi and build/x64/CpuBottleneckFix.asi
make test     # native unit tests
```

Third-party: [MinHook](https://github.com/TsudaKageyu/minhook) (BSD-2-Clause, in `third_party/minhook`).
See `DESIGN.md` for the module layout.
