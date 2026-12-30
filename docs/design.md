# Inhale: design

## 1. Goal and approach

A PC port of *Kirby and the Forgotten Land, Nintendo Switch 2 Edition + Star-Crossed World* by static recompilation,
following Longshot (GPL-3.0-or-later): Python tools lift AArch64 to C, clang compiles it, a native Horizon OS and
NVN2 runtime in C hosts it, and a Vulkan back end replays the NVN2 call stream. No CPU or GPU emulation.

The user supplies their own `.nup` package or extracted `exefs/` and `romfs/`. The repository holds no game files,
keys, or anything made from them, and its documents do not explain how to obtain or dump a game.

Decisions:

- One import of Longshot's tree at commit `31f8d8be`, with identical paths (`PROVENANCE.md`).
- Linux first. Longshot's Windows paths stay in the tree, unverified.
- The project's name through the tree is changed by a script, `scripts/rename_full.py` (S6; until then only the
  player-facing names and the dump variables were changed). It is one rule, so `scripts/sync_upstream.py` puts
  Longshot's files through it before merging them, and Longshot's later changes keep applying.
- This game's code goes in files of its own (`host/kirby_*.c`, `nx2/kirby_*.py`). The other game's code (`oot_*`)
  is gated on that game's build id, not deleted: deleting the host files breaks the link.
- First goal: the first rendered frame (stage S3).

## 2. What the package is

Measured by reading the package in place.

| Item | Value |
|---|---|
| Package | one `.nup`, 15424373958 bytes, 2 titles. Its file name has a non-ASCII character: never hardcode the path |
| Title 0 (code) | `04004d300c5ae001` v65536: `main` 22.9 MB, `sdk`, `subsdk0`, `rtld`, `main.npdm`; its romfs is empty |
| Title 1 (data) | `01004d300c5af001` v0: no exefs, romfs with 11326 files, 11.60 GB (the add-on's levels included) |
| Platform | Native Switch 2: program id prefix 04, no Switch 1 ACID, no `nvdrv` or `vi:u`, DT_RELR in all modules, PAC, LSE and LDAPR in the code, NVN names with DLSS |
| Modules | plain `NSO0` (LZ4), not ZBIC. The build id of `main` starts `395fc326` |
| Size | about 4.9 M instructions in total (Longshot's game: 17.7 M) |
| SDK | 19.3.7 (Longshot's game: 22.2.8). Middleware: G3d, Ui2d, Vfx2, Atk2, movie, NEX 4.6.10, PhysX 5.2.0; `subsdk0` is NVIDIA CUDA |
| Data formats | `.cmp` (a u32 and an LZ4 frame), `.webm` with VP9, `.opus`, `.bfstm`, `.bfsar`, 36 small `.bfsha` |

The package path comes from the `INHALE_NUP` environment variable or from the git-ignored `work/nup.txt`.

## 3. Stages

Each stage has an exit check. Its command output is kept under the git-ignored `work/runs/`.

**S0: the tools accept this package.** The game-free tests have 0 failures; the third-party hashes pass; the package
listing shows both titles; the code signals all say Switch 2; the build id of `main` starts `395fc326`.

**S1: lift everything and prove it.** 100% of the discovered instructions are translated; no indirect branch without
a jump table; every instruction form is bit-exact against Unicorn; every comparable function is identical. From the
import list: the use of `nn::aoc` and `MountAddOnContent`, what `main` imports from `subsdk0`, the VP9 and `nfp`
names, and the symbols no module provides.

**S2: the standalone program boots to graphics start-up.** The lift prints both thread hooks non-zero; the log shows
`boot:` lines for the libc inits, `nnosInitialize`, `nninitStartup`, every `DT_INIT` including `subsdk0`, and
`nnMain`; the game reaches `nvnBootstrapLoader`.

**S3: first frame.** A PNG shows the first logo or loading screen, and the list of NVN procs with no host
implementation that the game called is recorded here.

**S4: title and menus** (outline). Scripted input (`HOS_INPUT_SCRIPT`), one VP9 movie plays, a save round trip.

**S5: gameplay** (outline). The first level without flashes (`RX_VK_FLASH=1`), one add-on map loads, a profile with
`HOS_SAMPLE` and `scripts/prof.py`.

**S6: PC features and packaging.** `nx2/make_game.py` builds a game folder from the package, and the folder's
program starts with no arguments; a hot list and a profile for this game, with their effect measured; the in-game
menu shows no row or text of the other game; one scripted full rename, after which the tests pass and a second run
of the script changes nothing.

## 4. The lessons from MKW, as rules here

Carried over from Longshot's design notes, where each of them cost days in the project before it. They are the checks
that keep the renderer right for another game; `tests/test_doc_anchors.py` keeps the functions that enforce them
pointing here.

1. **Cross-queue `nvnCommandBufferWaitEvent` is honoured.** A game's queues pass stages back and forth with events;
   replaying them in arrival order on one Vulkan queue flashes. `gpu/vk/vk_replay.cpp` `submit_job` replays each
   submission as far as its waits allow, with per-queue state (`RX_VK_EVENT_WAITS=0` turns it off, for A/B only).
   A game whose queues share no event can still count on their order: this game's short compute queue is done on the
   console before its long queue's draws read what it wrote, and arrival order gets that wrong. `host/kirby_queue.c`
   keeps this game's order (section 9, "issue #6, the crystal overlay drops out for a frame").
   *Check early:* log the game's queues and event waits on the first boot.
2. **Nothing the replay reads comes from live guest memory.** Games write per-frame data ahead of the GPU: every
   read is from submit-time captures, and pools are captured from their creation, not their first GPU use
   (`gpu/vk/vk_memory.cpp`, `RX_VK_CAPTURE_POOL_MB`). *Check:* the mirror sync log's live-sync count stays near 0.
3. **Texture and sampler registrations are queued in order with the submits**, never applied out of band.
4. **GPU timestamps drive dynamic resolution.** A game with a resolution controller is fed by timestamp reports: the
   GPU time the replay reports (`gpu/vk/vk_replay.cpp` `NOP_REPORT_COUNTER`, scaled by `RX_VK_TS_SCALE`) must be
   scaled so the controller settles where the PC is, not at its floor. *Check:* the render size it picks over time.
5. **Clears after draws, and draws that sample a target their pass already wrote (or write one an earlier draw of the
   pass sampled), get passes of their own** (`gpu/vk/vk_draw.cpp` `clear_after_draws`, `draw_hazards`). A draw that
   samples a target it writes itself stays in the pass; where a driver answers that read wrongly (AMD's Windows
   driver), the draw is drawn into a copy of the colour target (`gpu/vk/vk_feedback.h`, section 9, "coloured discs on
   a Radeon 780M").
6. **2D views of 3D textures need `VK_EXT_image_2d_view_of_3d`.**
7. **The CPU saturates first.** The game's threads, the replay, captures and pipeline compiles share the cores, and
   extra helper threads have lowered the frame rate before. Thread counts are measured, never raised by default
   (`HOS_VCORES`, `RX_VK_CAPTURE_THREADS`, `HOS_THREAD_TIMES=<seconds>`, the `HOS_SAMPLE` profiler with
   `scripts/prof.py`).

Also inherited: hooks at fixed guest addresses belong to one game and are gated on that game's build id
(`hos_game_is_mkw`, `hos_game_is_oot`). This game's `main` overlaps the other games' address ranges, so an ungated
address compare can fire by coincidence.

## 13. Frame generation's presents, as rules

Carried over from Longshot's design notes as they are at `9af4808f`, under Longshot's number: the renderer's code
points here by it (`// doc: docs/design.md#13-frame-generations-presents-as-rules`, which `tests/test_doc_anchors.py`
checks), and that code is Longshot's. Longshot checked them on 2026-11-16 (Windows 11, RTX 5090, NVIDIA 621.24,
5120x2160 at 165 Hz with G-Sync, DLSS Frame Gen at 3x and 4x, PresentMon 2.3.0); none of it has been measured with
this game. Each fault these rules keep away looked like frame generation turned off: the FPS counter and the display
thread's own counts said the frames were made and on time, and the screen showed the game's frame rate.
`tests/test_framegen_fixed_pace.py` runs the timing functions through a model of the display loop. Longshot's notes
also name its method for rule 1 (its measure skill), which is not carried here.

1. **Frame pacing is measured on the screen, not in the log.** The display thread's `frame interpolation: ... shown on time`
   and `shown apart` counts are its present calls. After the call a present can still wait for the GPU: on 2026-11-16 the
   log had no late frame while PresentMon showed 32% (3x) and 45% (4x) of the frames on the screen under 2 ms. Read
   PresentMon's `DisplayedTime` (the share under 2 ms, its p10 to p90) and, for where a frame waited, `DisplayLatency` against
   `CPUBusy` (the call) and `GPULatency` + `GPUTime` (its GPU work).
2. **A fixed multiplier's set is shown on the game's timeline, in every present mode** (`gpu/vk/vk_framegen.cpp`
   `fixed_on_timeline`, `fixed_dues`, `pace_lead`), whatever Frame pacing says. An immediate (V-Sync Off) swapchain shows
   each present at once: a set presented as it came (its made frames and the game's within a millisecond) showed the
   game's frame and hardly the made ones. Evenly apart (the smoothed frame time over the set) the motion stutters as much
   as the game's frame times vary; on the game's timeline each frame moves as far as its time. Under FIFO (V-Sync On) a VRR
   display shows each present when it comes, one a refresh at most: as they came, a set's frames were a refresh apart and
   its last one waited for the next set (3x at 60 fps on 240 Hz: 4.2, 4.2 and 8.3 ms), so there a frame goes at its time
   but no sooner than a refresh after the one before was given (`fifo_slot`). `RX_VK_FG_TIMELINE=0` gives the old way
   back, for an A/B.
3. **The GPU's delay is fed back only from sets taken as they came** (`pace_delay`, `display_main`'s `as_came`). A set's
   frames are done with the game frame's GPU work, so its times wait for that (`fg.late_ns`). A set whose copies went to the
   GPU late for another reason (no swapchain image free, the display thread busy with the set before) would raise the delay
   by its own lateness, which sends the next set's copies later still: at 4x it ran to a whole game frame.
4. **A set presented ahead needs a frame slot per frame of both sets in flight, and two sets' spare swapchain images**
   (`gpu/vk/vk_replay.cpp` `present_slots_for`, `gpu/vk/vk_main.cpp` `create_swapchain`, `present_ahead_wanted`). Each present
   waits for the copy last made in its slot: with fewer slots than a set's frames, its 4th copy waited for its own first
   copy, and with a slot per frame of one set the next set's copy k waited for the shown set's copy k, each so for all the
   game's work queued before it, while frames of the shown set were due. The slot count is the swapchain's
   (`dev.swap_slots`), set when it is made for its sets, in every present mode; `RX_VK_FG_TIMELINE=0` keeps 3. An app may hold at most
   imageCount - minImageCount acquired images (an NVIDIA surface: 8 images, 6 spare): the next set's copies go as images
   come free (`copy_up_to`), never all or none. The slots are also how many copies may still be on the GPU: what a copy
   reads lives through `kPresentSlotsMax` presents after it (the overlays' staging buffers and old textures,
   `gpu/vk/vk_imgui.cpp` `kFramesLater`; Dear ImGui's vertex buffers, `ImageCount`). At 4, frame generation at 3x and up
   let them go while copies could still read them (a test-only log showed it on an RTX 5090; a likely cause of a
   tester's lost device on an RTX 5080, not reproduced).
5. **A present waits on the queue it is made on.** On the replay's graphics queue it waits behind the game's next frame (3 to
   12 ms at 5120x2160), and a second queue of the graphics family takes turns with it on the GPU. A compute family's queue
   runs beside it (`RX_VK_PRESENT_QUEUE`, `vk_main.cpp` `create_device`): 0.1% of the frames under 2 ms, on the screen 4.9
   to 6.9 ms apart at 3x (p10 to p90), each present's call to the screen 1.3 ms instead of 6.6. It is on by default
   with NVIDIA's driver 621.24 and newer on Windows, where it was measured; Hookshot issue 1161, before the fork (an
   RTX 4090 on NVIDIA's 621.14 had a black screen with it on), was never placed, so older drivers, other drivers and
   Linux keep the replay's queue until they are measured, and `=0` is the way back.
6. **Under FIFO the made frames do not queue** (`gpu/vk/vk_framegen.cpp` `fifo_catch_up`, `fifo_pick`,
   `gpu/vk/vk_reflex.cpp` `fifo_min_interval_us`). FIFO shows one frame a refresh: when the game's frame rate times the
   multiplier passes the refresh, the frames queue in the sets taken ahead and their refresh slots, the game is held
   back, and each game frame reaches the screen later and later (RTX 5090, 165 Hz: 3x, 40 to 51 ms after its hand-over
   before the timeline under FIFO and 65 to 82 ms with it; at 2x under the refresh, 15 and 22 ms; 6x, the game held to
   27.5 game frames a second (45.7 with V-Sync Off) and each game frame presented 138 ms after its hand-over). FIFO's catch-up (`display_main`'s `take`): a set
   whose game frame, its last, would be shown over a refresh after its own time keeps the most frames that bring it
   within one, the ones left out spread over the set so the picture moves in even steps (6x with 3 shown: the 2nd, 4th
   and 6th), and their copies are not made, so no image is held for them. Past the refresh the screen then shows 160 to
   165 frames a second at 165 Hz, each game frame within a refresh of its time, the game at its own rate (the model in
   `tests/test_framegen_fixed_pace.py`: 3x, 4x and 6x at 33 to 60 game frames a second; in the game, 6x: the game at
   52 to 55 frames a second and each game frame on screen 46 to 52 ms after its hand-over). At most all but one made frame is left out:
   at 2x the one made frame stays, as a set of one frame is not presented ahead. The GPU's delay is fed back against
   the set's first frame whichever frames are shown: a copy takes as long for any of them, and against the first one
   shown 6x ran the delay down to 0, so its frames came due before their copies and a frame more a set was left out.
   For a G-SYNC or
   FreeSync display, `RX_VK_FG_FIFO_CAP=1` has NVIDIA Reflex's sleep, while frames are made, hold the game to the
   multiplier's share of refresh - refresh²/3600 frames a second (157 at 165 Hz: 52.5 game frames at 3x), as NVIDIA's
   own Reflex keeps a G-SYNC display under the refresh with V-Sync (with the first catch-up, 3x on 165 Hz: 29 ms on
   screen with a 60 cap against main's 45 to 51 before the timeline under FIFO, and 39 uncapped against 33 to 40). It is off by default: a
   display of a fixed refresh then has refreshes without a new frame (7 a second at 165 Hz), and the game cannot tell
   the two apart.

## 5. Risks, ranked, with the stage that settles each

1. The data lives in a second, romfs-only title: certain to need work. S1 (imports), S2 (the first `fs:` lines).
2. SDK 19.3.7 against a runtime fitted to SDK 21 and 22: thread layout, hooked names that moved, NVN version. S1 to S3.
3. `subsdk0` is NVIDIA CUDA: its init runs at boot, and it may hold instruction forms the lifter lacks. S1, S2.
   Fallback: make its init fail so that PhysX stays on the CPU (untested).
4. DLSS and acceleration-structure NVN procs have no host implementation; harmless unless called. S3, settled by S5.
5. Shader lowering for this engine's programs. S3.
6. The VP9 movie function names may differ in SDK 19; `HOS_NO_MOVIES=1` goes around them until S4.
7. Engine script or dispatch code that makes indirect branches without tables. S1.
8. NEX and the network services answered by stubs that return 0. S4.
9. `mii`, `nfc`, `ngc`, `nim`, `notif`, `ectx` have neither hooks nor stubs. S4 or S5.

## 6. Reused unchanged from Longshot

`nx2/nso2.py`, `image.py`, `insn.py`, `lift_fixes.py`, `poll.py`, `rtgen.py`, `standalone.py`, `build.py`,
`census.py`, `imports.py`, `test_insn.py`, `test_leaf.py`; `third_party/a64-kit`; `tests/run_all.py`;
`scripts/check_third_party.py`, `scripts/inhale_ctl.py`, `scripts/prof.py`; all of `gpu/vk`; `host/nn_video.c`,
`nn_codec.c`, `nn_audio.c`, `nn_fs.c`, `hos_svc.c`, `control.c`.

## 7. Not verified yet

- The geometry stage (section 9, "issue #27, mouthful forms drawn wrong") beyond Scissor-Lift Mouth and Ring Mouth on
  the RX 7900 XTX: the other four forms, the add-on's meteor areas, NVIDIA, Intel, Windows. No shot of the build
  before the change was taken on this PC: the "before" pictures are the issue's.
- The 3D frame at the output size (section 9, "issue #1, dynamic resolution") on a 4K screen, in a window or full
  screen, and at an output between 2560 x 1440 and 3840 x 2160. NVIDIA and Windows were checked headless only, with the
  size in the ini as the menu saves it ("The menu's 4K" in that section).
- The game's dynamic resolution off by default (the same section, "Off by default"): the fixed 2560 x 1440 scene on a
  weak GPU at a small output (a 1080p monitor), and the handheld profile as that PC's way out, chosen in the menu. Why
  handheld drew at a docked level's size in one run.
- What `subsdk0` (CUDA) does after its init: its `DT_INIT` runs, but no `cu*` call has been seen yet.
- The NVN API version this game's `sdk` expects, and the SDK 19 thread layout beyond a clean start of the game's threads.
- The first start's shader preparation (section 9, "issue #1"), on another GPU than the RX 7900 XTX: NVIDIA, Windows,
  and the issue's RTX 5080 at 4K. How many of a player's pipelines the shipped lists hold at other settings than the two
  lists' (the blend state and vertex strides differ, not the shaders).
- The depth mode fix (section 9, "the picture that stays wrong until `cache/` is deleted") in a window, on NVIDIA and on
  Windows, and why deleting `cache/` cured the picture for the reporter.
- Why the presents sometimes drop to 7 a second while the movie player starts (S4, section 9): seen twice, not explained.
- One of three runs sampled with `HOS_SAMPLE_ALL` (`work/runs/s5x/c4.txt`) fell below 6 presents a second at the first zone
  change and stayed there; no unsampled run did. The sampler unwinds inside a signal handler: suspected, not proven.
- The Star-Crossed World stages (`DlcLevelN`) but the first, which a player's save reached on 2026-11-20 (section 9,
  "issue #6").
- Issue #6's fix as committed, played: the runs that showed it were of a test build that also kept the virtual core
  during a hand-over (section 9, "issue #6", the open point).
- The fix of the 10 s stall at the start (section 9, "issue #6", "The stall at the start, fixed"): headless only, not
  played; and the lower waiter's case it does not cover (same place).
- The Windows build, on Windows 11 with Visual Studio Build Tools 2022, LLVM's clang and FFmpeg from vcpkg
  (`x64-windows-static-md`, in a CPM-style folder named by `RX_CPM`): `tests/run_all.py` passes (3 checks that build the
  lifter fail only with MinGW's clang first on `PATH`; they pass with the Visual Studio environment), `nx2/build.py
  --standalone` links `inhale.exe` and `inhale_vk.dll`, and the game runs through the boot and the first scene on an
  RTX 2080 SUPER at 60 presents a second, with nothing in the log but the usual unimplemented imports. Not yet looked at
  on screen: which scene that is, input, audio, the movie. The llvm-mingw route (`LONGSHOT_MINGW`) builds and runs too
  (section 9, "the release packages").
  Slow in a window over Remote Desktop (21 to 25 presents a second, the main thread blocked 3.7 s of every 5 s in GPU sync
  waits while the GPU was busy 4 ms a frame): the same build run headless over ssh gives 60.0 with 0.1 s blocked. The
  remote display adapter paces FIFO presents (V-Sync On); the registry value `DWMFRAMEINTERVAL` = 15 (the RDP frame
  interval, as the user set it) fixed it: 60 in the window afterwards (the player's report). Not a defect of the host or the renderer.
- Rumble in the game with a pad in hand (section 9, "issue #2"): the SDK's file readers run and read the game's
  files, but no run here made the game play one. Why the game's script switches a player's rumble off 2.3 s after the
  last scripted press.
- `make_game.py`'s `--romfs-from` and its folder input (`--game <folder>`, `--exefs` with `--aoc`) on a real dump:
  covered by tests with made-up files only. The package path and `--update` were run for real (section 9, S6).
- Whether the profiles add anything to the hot list: the three measured runs differ more among themselves than from
  the hot list's (section 9, S6).
- AMD's Windows driver and an integrated GPU (section 9, "coloured discs on a Radeon 780M"): checked on a Radeon 780M
  for the title screen and the first stage's walk from the beach into the jungle, headless over ssh, and no further.
  Not checked: the fix in a window in the player's hands, other stages, AMD's older Windows driver branch (RX 5000
  and RX 6000) and AMDVLK, what the two copies cost at other scene sizes, and the two programs that sample the depth
  target they write (`cb8d129794535ac7`, `e169c16f0c368e7b`), which stay as they are.
- The Shadow resolution row for this game (section 9, "issue #7, shadow resolution"): checked in the first stage's
  walk on an RX 7900 XTX, docked, and handheld for the size only. Not checked: NVIDIA, Windows, later worlds and
  their stages (whether one sets a size of its own), shimmer as the camera moves, the menu row in a player's hands,
  and its restart in play: the "After restart" tag and the question on closing the menu (game-free test only).
- Issue #14's fix on screen (section 9, "issue #14"): the Star-Crossed World stage bubble with the face's icon, and the
  arena entry, the hero panel and the ball minigame. Checked only that the game reads the four archives other than the
  DLC marker's from the faces' files.
- The menu rows kept for this game that were not tried in play: Mouse camera, Button prompts, Walk mode, and Output
  resolution on a screen that is not 16:9. The microphone rows are hidden for this game instead: it imports the SDK's
  input-stream API but no game code calls it (section 9, "the microphone rows").

## 8. Status

| Stage | State | Notes |
|---|---|---|
| Import | done 2026-11-16 | Longshot `31f8d8be`; two commits |
| S0 | done 2026-11-16 | tests 575 passed, 0 failed (522 without the system's Vulkan and SPIR-V headers); six signals say Switch 2 |
| S1 | done 2026-11-16 | 4801605 instructions, 100% translated; instruction and function tests pass; one unbounded jump table, in `rtld` |
| S2 | done 2026-11-17 | every `boot:` line, `nnMain`, NVN device, pools, 3840x2160 window textures; the game then loads from `aoc1:` |
| S3 | done 2026-11-17 | 60 presents a second; the online and difficulty screens draw; no NVN proc without a host implementation was called |
| S4 | done 2026-11-17 | scripted input; the opening movie plays (2296 pictures, with its sound); the game's sound plays; a save is read back at the title screen |
| S5 | done 2026-11-17 | the first stage at 60 presents a second, the beach into the jungle with 0 flashes (`RX_VK_PIPE_SKIP=0` by default); the hint movies play; all data loads from `aoc1:`; a profile; tests 575 passed |
| S6 | done 2026-11-17 | `make_game.py` from the package to a folder that starts with no arguments (60 presents a second); a hot list (CPU time down 10%) and profiles; the menu without the other game's rows; the name changed by `scripts/rename_full.py`; tests 575 passed |

Work after the two import commits is in five commits: the rename alone (what `scripts/rename_full.py --write` does
to the tree before it, with the script, and nothing else); the fork's documents and the files changed at import
(`PROVENANCE.md`); the stages S0 to S6; the sync script; the notes for coding agents.

## 10. The release packages

`.github/workflows/release.yml` makes them on Linux runners (a `v*` tag: a release; a push to `main` or Run workflow:
the rolling `nightly` prerelease, with `SHA256SUMS`, unsigned), in an Ubuntu 22.04 container
(`packaging/linux/docker.sh`; its image built once per `packaging/linux/Dockerfile` by `.github/workflows/pkg-image.yml`
and pushed to `ghcr.io/<owner>/inhale-pkg-build:<first 16 hex digits of the Dockerfile's SHA-256>`, so a release does
not reach Launchpad or the Ubuntu mirrors). Since the port's second milestone (2026-12-16) every package carries
upstream's builder:

- `inhale-builder-<v>-linux-x64` and `inhale-builder-<v>-windows-x64.exe` (`packaging/release.sh linux|windows`): the
  release's `inhale-builder`, made as upstream's release jobs make theirs (`docs/dev/reference/releases.md`) with its
  own tools. `scripts/inhale_builder.py` builds `inhale-packager` and the program (Linux: linked by `tools.lock`'s clang
  against its glibc 2.35 sysroot; Windows: cross-built with llvm-mingw), and `game-rust` the game's Rust
  (`libinhale_rs.a`, RenHDrum built into it since upstream's `2500534d8` range: a player's build of the carried tree
  links it and needs no Rust). `packaging/gen_shaders.py` compiles the tree's own shaders in the checkout
  (`gen-shaders all --pinned`, upstream's `mise run shaders`, with the pinned Rust and `tools.lock`'s glslang for
  Linux): nothing compiled is checked in since upstream 4, and the pack carries them.
  `inhale-packager tools install` unpacks `tools.lock`'s tools for the system (each archive from upstream's store,
  checked by its SHA-256), `compile --third-party-objects` builds the third-party objects with them in a copy of the
  tracked tree and the compiled shaders, `release sources` packs the tree, the shaders, the objects, the Rust library
  and the tools, `release
  attach` appends the pack to the program, `scripts/inhale_builder.py check` reads it back, and `release dry-run` runs a
  player's build's dry run from it (Windows': the packager's own over the pack unpacked). No `last-objects`,
  `fetch-bases`, `deltas` or `files`: they need upstream's signing key and channel, and this fork has neither
  (`scripts/release_keys.json` holds no key). `work/` is out of the Cargo workspace (`Cargo.toml`, `(inhale)`), since
  RenHDrum's copy is built there.
- `inhale-builder-<v>-<platform>-recomplauncher.zip` (`inhale-packager release recomplauncher`): the program as
  `Inhale` (`Inhale.x86_64` before upstream's `674489ddf` range), or as `Inhale.exe` made a windowed program, and
  `packaging/recomplauncher.json`.
- `Inhale-x86_64.AppImage` (`packaging/linux/appimage.sh`): the full `inhale-builder` as `usr/lib/inhale/Inhale`,
  and the packer's runtime (`packaging/linux/deps.sh`). inhale-builder keeps its game beside itself (its version
  folder), and the image is read-only, so `AppRun` copies it into `$XDG_DATA_HOME/inhale/Inhale`
  (`~/.local/share/inhale/Inhale`) when that copy is missing or of another `VERSION` (written beside it and renamed
  in, so a game still running from the old one keeps its file), then runs the copy on RecompLauncher's profile
  (`~/.config/Inhale`), `--play` too; `--cli <arguments>` runs it with them. Neither takes the variables the
  AppImage's runtime sets (`APPDIR`, `APPIMAGE`, `ARGV0`, `OWD`, `LD_LIBRARY_PATH`).
- `Inhale-Setup-x64.exe` and `Inhale-Windows-x64.zip` (`packaging/windows/build.sh`, after `release.sh windows`):
  `Inhale.exe` and `recomplauncher.json` from RecompLauncher's zip, `inhale.ico`, `licenses\`. NSIS
  installs per user into `%LOCALAPPDATA%\Programs\Inhale`, which is the builder's version folder: the game goes into its
  `builds\default`; the build's work folder and caches go to the user's cache folder
  (`build_driver::layout::cache_root`), unless the version folder holds a `cache\` already. Its shortcuts and its last
  page start `Inhale.exe --profile "%APPDATA%\Inhale"`. The uninstaller removes only the names it installed (and the
  window's `python\` and `gui\` of earlier versions), and asks before it deletes `builds\` and `cache\`; saves and
  settings are in the profile (`%APPDATA%\Inhale`) and stay.

**The builder's own windows, and no window of this fork's (2026-12-18).** Up to the port's M6 a window of this fork's
(`packaging/gui/inhale_builder.py`, tkinter on a bundled CPython) chose the game, ran `build --output json` and
started the game. Upstream's `0859fd036` (in v4.1.0) gave `inhale-builder` windows of its own: a setup that finds or
is given the copy and builds it, a progress window while a build runs, error and crash windows. With both, Play
opened the builder's window over the fork's (`--output user` asks for the builder's windows since then), so the
fork's window was taken out with its Python, and every package starts the builder as RecompLauncher's manifest does
(`start`: `--profile {config}/Inhale`; `tests/test_packaging_scripts.py` checks AppRun and the installer against it).
Two things the window did moved into the builder as `(inhale)` lines: the setup takes a folder with `exefs/` and
`aoc/` and no `romfs/` (`builder/crates/ui/src/lib.rs`, `choose`, as `build_driver::options` takes it), and on
Windows the saves of v0.8's window's default game folder (`%USERPROFILE%\Games\Inhale\user`) are among
`build_driver::play::earlier_saves`. A game folder chosen elsewhere then is the player's to copy (README).

**RecompLauncher.** `packaging/recomplauncher.json` follows upstream's: `start` runs the program with `--profile
{config}/Inhale`, `prepare` runs `build --game {input:game} --profile {config}/Inhale --output recomplauncher` (done
when `{install}/builds/default/inhale_build.json` is there), exit codes 120 (not built), 121 (failed: its log
`builds/default/logs/inhale_update.log`) and 123 (already running). The saves and the settings are the profile's
(`{config}/Inhale/saves/save`, `settings.ini`), with the v0.8 places listed after. Its check is `nup_build_id` 395fc326
(`game-files/src/kirby.rs` `BUILD`). Its ten settings are rows this game's menu shows; Frame generation offers Off and
Auto only (section 9, "played by hand past the first boss"). No `prepare.options` and no `dumps` (#33).
`tests/test_recomplauncher_inhale.py` checks all of this against the sources. Up to v0.8 `prepare` ran `--cli --prepare`
into `{install}/Inhale`, and a game built into the folder Inhale was unzipped into replaced its `Inhale.exe` (#45):
there is no game folder to choose any more, so that cannot happen.

**The game's log on a launcher start** is the game folder's `logs/inhale_log.txt` (upstream's gate, `host/hos_main.c`:
written when stderr is nowhere or Steam's pipe). inhale-builder starts the game with no stderr of its own, so it logs as
from its icon; `folders.logs` is `{install}/builds/default/logs`.

`packaging/pins.txt` lists what the packages download besides upstream's tools: Python 3.12.16 for each system and the
AppImage's packer (`packaging/fetch.py`, into `work/pkg/dl`). The shipped pipeline state lists
(`assets/pipeline_states/`, section 9, "issue #1") are in the builder's pack with the tree. The hot list
(`packaging/profiles/hot_funcs.txt`, section 9, S6) is not used since the port's first milestone: upstream's builder
takes a guest profile (`assets/profiles/guest.profile.xz`) instead, and this game has none yet.

## 9. Findings

### 2026-11-16, S0

- `nx2/nup.py` listed a title without an exefs by indexing dir `0xffffffff`. `walk` now yields nothing for a tree a
  title does not have; the code title is the newest title with an exefs; a title with a romfs and no exefs is a data
  title and unpacks to `<dump>/aoc/<title id>/romfs` (`nx2/kit.py` `data_romfs` finds it).
- The package's metadata has no name record: `nx2/game_title.py` names the title by id.
- `nx2/kit.py` reads `INHALE_WORK`, `INHALE_DUMP`, `INHALE_EXEFS`, `INHALE_ROMFS` first, then the `OOT_` names.
  Each name is written out where it is read, because `tests/test_lift_cache.py` finds the lift's variables that way.

### 2026-11-16, S1

    $PY nx2/lift.py                      85548 functions, 4801605 instructions, 100.0000% translated, 13 s
    $PY nx2/census.py --nx2              untranslated words are udf and padding only, in every module
    $PY nx2/test_insn.py --per 6 --states 12      583 forms, 34536 cases, 0 failures
    $PY nx2/test_leaf.py --count 3000 --states 4  1363 functions, 3229 cases, 0 differences
    $PY nx2/test_leaf.py --calls                  1695 call trees, 4748 cases, 0 differences

- One indirect branch without a table: `rtld+0x220`, the tag switch of rtld's dynamic-section parser. The standalone
  program does not run rtld (the image is relocated at lift time), so it is not reached.
- `subsdk0` has no instruction form the lifter lacks.
- Both test harnesses were written for Windows (`VirtualAlloc`, structured exceptions). `nx2/test_leaf.py` now also
  builds on Linux (`mmap`, signals); `nx2/test_insn.py` replaces the vendored harness's two Windows lines at run time.
- The other game's lift hooks (`oot_wide`, `oot_fov`, `oot_shadow`, `oot_jitter`) are installed only for its build id
  (`nx2/lift.py`). `nx2/oot_patches.py` is the empty stand-in, so `nx2/chunks.py` needed no gate.
- Imports: `main` takes 899 symbols from `sdk` and 49 from `subsdk0`, all of them CUDA driver calls (`cuInit`,
  `cuCtxCreate_v2`, `cuMemAlloc_v2`, `cuLaunchKernel`, ...): PhysX's GPU path. `subsdk0` takes `NvRmGpu*`, `NvOs*`
  from `sdk`. No module provides eight `glslc*` names (weak, the online shader compiler).
- Add-on content: `nn::aoc::CountAddOnContent`, `ListAddOnContent`, `nn::fs::MountAddOnContent`,
  `QueryMountAddOnContentCacheSize`, beside `MountRom`.
- Movies: `nn::codec` `Vp9Decoder` names of SDK 19 (`InitializeVp9Decoder` with and without a work buffer,
  `RegisterVp9DecoderBuffer`, `SubmitVp9DecoderInputBuffer`, `AcquireVp9DecoderOutputBuffer`, ...). `host/nn_video.c`
  has SDK 22's names (`...ByRemoteMemory`, `...ByTransferMemory`): 21 of its functions match no symbol here. S4.
- `nn::nfp`: 11 names, all answered by stubs.

### 2026-11-17, S2

Run: `work/sa/build/inhale work/sa/image/image.bin --romfs <code title's romfs, may be empty> --aoc work/dump/aoc
--user work/user`, with `HOS_HEADLESS=1 HOS_AUDIO=0 HOS_NO_MOVIES=1`. The whole build takes about 75 s (20 jobs).

What stopped the boot, in order, and the fix:

1. `nn::mem::StandardAllocator::Initialize(NULL, 20 GB)` aborted in `nninitStartup`: the SDK's
   `VammManager::IsVirtualAddressMemoryEnabled` asks `svcGetInfo(16)` (system resource size) and takes 0 as "off".
   `main.npdm` says 0x1000000. `gen/hos_image.c` now carries it (`hos_system_resource_size`) and `host/hos_svc.c`
   answers it.
2. A static initializer of `main` uses `std::random_device`, which ends in
   `nn::crypto::GenerateCryptographicallyRandomBytes` and the `csrng` service. HLE in `host/kirby_hle.c`.
3. `nn::audio::IsValidAudioRendererParameter` was a stub answering 0: abort. HLE answers 1.
4. The game waits until `nn::audio::GetMemoryPoolState` says Attached (1). `host/nn_audio.c` now tracks attach and
   detach requests and answers it.
5. `nn::hid::GetTouchScreenState<16>` (the singular form) aborted in the lifted SDK. HLE forwards to the plural one.

Settled:

- The data title is add-on content index 1. The game mounts the code title's (empty) RomFS as `content:` and the data
  as `aoc1:`, and reads everything from `aoc1:`. `host/nn_aoc.c` lists the titles under `--aoc` (or `HOS_AOC`) and
  mounts them.
- Both thread hooks are found (`0x84e0ac38`, `0x84e0ac40`) and the game's threads start with them.
- The other game's return-address compares in `host/hos_thread.c` and `host/nvn_native.c` are behind
  `hos_game_is_oot()`. `host/hos_main.c` still holds that game's debug and cheat code with fixed addresses; it runs
  only from its menu and the control bridge, and is to be gated before S4.

Open, seen in the last boot (40 s, no abort, no frame):

- 184 imports are answered by stubs. Called so far: `nn::hid::GetNpadState` (five state types),
  `GetSupportedNpadStyleSet`, `GetNpadJoyHoldType`, `GetSixAxisSensorState`, `EnableVibrationNxCompatibleMode`;
  `nn::oe::GetDefaultDisplayResolution` and its change event; `nn::audio::SetDownMixParameterEnabled`;
  `nn::codec::GetOpusDecoderWorkBufferSize`; `nn::nfp::Initialize`, `AttachAvailabilityChangeEvent`, `ListDevices`;
  `nn::nifm`, `nn::bcat`, `nn::prepo`, `nn::socket` `Initialize`; `nn::pl::GetBuiltInFontDataSet`;
  `nn::ro::ProtectRelro`. Not yet called but needed for sound: the `AudioOut` family, `GetVoicePlayState`,
  `ExecuteAudioRendererRendering`, the delay effect, the resampler, the Opus and AAC decoders.
- After NVN start-up (device, three memory pools, sampler and texture pools, two syncs, two 3840x2160 window
  textures, window, queue) the main thread issues no submit and no present. Settled in S3.
- The process ignores SIGTERM while running; runs are ended with SIGKILL.

### 2026-11-17, S3

Evidence: `work/runs/s3/first_frame.png` (present 300 of a headless run, `RX_VK_SHOTS=<dir> RX_VK_SHOT_EVERY=100`): the
"connect online" dialog. `work/runs/s3/first_frames_sheet.png` is from before fixes 3 and 4 (presents 15 to 360). Log
with `--trace`: `work/runs/s3/origin1.txt`.

What stopped the first frame, and the fix:

1. The main thread slept in a loop in `main+0x65b460`: it asks `nn::pl::GetBuiltInFontDataSet` for the console's six
   built-in fonts every 100 ms until the answer is true, and the stub answered 0. Found with a backtrace of every
   thread (`work/gdbbt.sh <name> [seconds]`: the run under gdb, interrupted; `HOS_SAMPLE` is Windows only). The HLE in
   `host/kirby_hle.c` answers with the bundled Libertinus Sans for every type; `nx2/build.py` compiles
   `nx2/ui_fonts.py`'s file into the program too. The entry layout (0x18 bytes: type, flag, address at 8, size at 16)
   is read from the lifted `sdk+0x4fc650`.
2. `nn::fs::CommitSaveData("save")`, SDK 19's name of `nn::fs::Commit`, aborted in the lifted SDK after the game wrote
   its first `save:/system`, `file0` to `file2`. The HLE first answered 0, when `host/nn_fs.c` wrote save files in
   place. The upstream v3.1.1 sync (`7c44554`, in v0.4.0 and v0.4.1) made saves staged: the game writes into
   `<user>/save-work/<uid>`, `nn::fs::Commit` publishes that into `<user>/save/<uid>`, and each `MountSaveData`
   starts the work copy again from `save/<uid>`. With the HLE still answering 0, nothing was published, and every
   start lost the last one's progress (issue #24). The HLE now calls `nn::fs::Commit`'s and returns its result;
   `tests/test_kirby_save_commit.py` builds `nn_fs.c` with it and checks a written file reaches `save/<uid>` and a new
   mount.

3. Every text was upside down, pane by pane. The game draws each text into a small texture of its own and then draws
   that texture. It never calls `nvnDeviceSetWindowOriginMode`, so its origin is NVN's default, the lower left, where
   +y of clip space is the higher row; the back end flipped every viewport, as the upper-left origin of the two games
   before needs. Found with a frame dump (`RX_VK_DUMP=<present>`). The host now tells the back end the mode
   (`MkwVkHost.origin_lower_left`, API version 26): with a lower-left origin `gpu/vk/vk_draw.cpp` leaves the viewport
   as it is and swaps the front face, and `gpu/vk/vk_replay.cpp` `blit_crop_to_rect` presents bottom row first.
   Not covered: the presents that do not go through that blit (frame generation, the temporal upscalers), and the
   frame dump's pictures, which show row 0 on top.
4. `nn::hid::GetNpadState` (five styles) and `GetSixAxisSensorState`, the singular forms, were stubs that left the
   game's state unwritten: the game answered its first dialogs by itself. HLEs forward to the plural forms.

Settled:

- NVN procs with no host implementation that the game called: none (no `is not implemented` line in 60 s).
- Shader lowering: the 2D screens draw with no renderer complaint in the log. 3D scenes are not reached yet.
- Queues: the game submits to two queues, three submits a frame; presents hold 60.0 a second headless.
- The live-sync count of the mirror log stays 0 (rule 2 of section 4).

Open, for S4:

- `nn::hid::GetSupportedNpadStyleSet` and `GetNpadJoyHoldType` are still stubs.
- Seen before fix 4, when the dialogs answered themselves: after the difficulty screen the game loads the first stage
  (`gfx/Step`, `lyt/Pause/StageTitle/Lv1`) and the frames are black, 3 draws and 1 dispatch each. Stubs called on
  the way: `nn::web::ShowOfflineHtmlPage` (once, right after the first screen), `nn::movie::Initialize`,
  `nn::audio::GetVoiceNodeId`, `GetVoicePlayState`, the delay effect's setters,
  `nn::vi::QueryDisplayBufferMaxResolution`. The opening movie is the first suspect (`HOS_NO_MOVIES=1` was set, and
  `nn::movie` has no host implementation).

### 2026-11-17, S4

Run: `HOS_INPUT_FRAME_CLOCK=1 HOS_NO_MOVIES=0 HOS_INPUT_SCRIPT="10:LEFT,12:A,16:A,20:A,24:A" HOS_VIDEO_LOG=1
RX_VK_SHOTS=<dir> RX_VK_SHOT_EVERY=240 RUNDIR=s4 work/boot.sh <name> 90` (`work/boot.sh` keeps `HOS_NO_MOVIES=1` unless
it is given; the pictures' folder must exist). With `HOS_INPUT_FRAME_CLOCK=1` the script's seconds are 60 presents:
the start takes 3 to 15 s of wall clock from run to run, and a wall-clock script then presses `LEFT` before the first
dialog takes input (the game stays on "connect online" and calls `nn::web::ShowOfflineHtmlPage`). The same variables
work with `work/gdbbt.sh` (`RUNDIR`, `HOS_NO_MOVIES`). Last log: `work/runs/s4/mov9.txt`.

Done:

- Scripted input works: "Do Not Use", the notice after it, the difficulty screen. The game then starts its movie
  player (threads `MoviePlayerMain`, `MovieEventHandler`, `MediaExtractorWorker`, `VideoDecoderThread`,
  `AudioDecoderThread`) on `aoc1:/mov/EventMovie/Opening.webm`. With `HOS_NO_MOVIES=1` the file is "not found" and
  the frames stay black: that was the black after the difficulty screen.
- The lifted `nn::movie::MediaExtractor` demuxes the WebM by itself (class members stay lifted; only the free
  functions `nn::movie::Initialize`, `IsInitialized`, `Finalize` are stubs, and the game goes on with them).
- The VP9 decoder's SDK 19 names are on `host/nn_video.c`'s functions (`host/kirby_hle.c`): `MakeDecodeImagePreference`
  and `InitializeDecoderImagePool` with a `CodecMode`, `CalculateVp9DecoderWorkBuffer`, `InitializeVp9Decoder` with a
  work buffer, `GetVp9DecoderSubmissionReadyEvent` with an out pointer, `GetVp9DecoderOutputBufferProperties` with a
  colour space (its index is on the stack). Before, the first `AcquireVp9DecoderOutputBuffer` answered an error and
  the game aborted. Now: `video: VP9 decoder ready on vp9`. `work/plt.py <addr>` names the import behind a PLT stub
  of `main`.
- `tests/test_audio_output_devices.py`, `tests/test_microphone_test_gain.py` and `tests/present_source_crop_test.cpp`
  follow API version 26 and the new host callback.
- The movie player is the game's own code in `main` (0x8088d000 to 0x80895000, decoders' wrappers at 0x80450000 to
  0x80459000), not the SDK's player. Four things stopped it, in the order found:
  1. `nn::os::TimedReceiveMessageQueue` had no host function: the lifted SDK body ran on a queue the host had made and
     slept forever in `InternalCriticalSection::Enter` (`MovieVideoInputReadThread`, `MovieAudioInputReadThread`).
     Now in `host/nn_os_sync.c`. An audit of the SDK's `nn::os` exports against the host's functions (577 exports,
     140 with a host function; `main` imports 116) found one more of this kind that `main` imports,
     `BroadcastConditionVariable`: added too (wakes every waiter), not seen called in these runs.
  2. The `nn::audio::AudioOut` family (15 imports) was stubs: channel count, rate and sample size read 0, the first
     `AppendAudioOutBuffer` answered false and the player went on without sound. Now in `host/nn_audio.c`: one
     output, 48 kHz, 16 bit, 2 or 6 channels; the renderer thread plays the queue (240 frames each 5 ms, with the
     device off too) and signals the game's event for each buffer played. The game queues four buffers of 10 ms and
     refills one for each signal, on `MovieEventHandler`. It never asks for a played sample count.
  3. `host/nn_video.c` opened libavcodec's VP9 decoder with frame threads, which give a picture back only once three
     more are in; this player submits one picture and waits for it. VP9 now decodes with tile threads: the first
     picture comes back (`video: acquire 3: 1920x1080 pts 0`).
  4. The decoder's submission-ready event was signalled once, when made, and again only after the decoder had been
     full. This player clears the event each time it wakes and submits one picture: it never submitted a second.
     `input_room` now signals at every call with room.
- The opening movie plays to its end (`work/runs/s4/mov12.txt`, 240 s): 2296 pictures of 1920x1080 in 76.5 s, 1.9 ms
  to decode each, none skipped, 0.07 s from the movie's clock at the end, then `Stop`; 60.0 presents a second all
  through. Pictures: `work/runs/s4/movie_sheet.png` (colours and orientation right). Sound: `HOS_AUDIO_DUMP=<wav>`
  works with `HOS_AUDIO=0`; the dump has the movie's sound for those 76 s (peaks about 15000 of 32767).
- After the movie the game writes `save:/system` and `save:/file0` and starts the first stage: a 3D scene, drawn at
  60 presents a second (`work/runs/s4/after_movie_sheet.png`).
- The present stall of the first S4 runs (7 presents a second, the main thread's `nvnSyncWait` 70 to 140 ms each,
  each wait satisfied, GPU time 0.2 ms a frame) is not explained. Runs with the movie started and no picture decoded:
  it came in `mov2` and `mov7`, not in `mov4`, `mov5` or under gdb (`stall1`). With the first picture decoded (`mov9`)
  the rate dipped twice for a few seconds and came back to 60. The wait is in `gpu/vk/vk_replay.cpp` `wait`.

- The game's own sound was silent (0 in the dump, before and after the movie) though its voices were made:
  `nn::audio::GetVoicePlayState` was a stub that answered 0, "started", and the sound engine starts only the voices
  it reads as stopped, so it never called `AppendWaveBuffer` or `SetVoicePlayState` (0 calls with `HOS_HLE_STATS=1`).
  The host function answers the state the game set last. Now `HOS_AUDIO_STATS=1` shows 2 to 6 voices playing and
  the dump has sound on the title screen and in the stage (`work/runs/s4/snd2.txt`, `snd2.wav`). Not listened to.
- Save round trip: after the movie the game wrote `save:/system` and `save:/file0`; the next boot shows the title
  screen with "File 1, Continue, Select File", and `A` there enters the stage with its HUD
  (`work/runs/s4/second_boot_sheet.png`). A first boot (no save) has no title screen: its three dialogs, the movie,
  the stage. With a save the script is `HOS_INPUT_SCRIPT="10:A"`; for a first boot again, move `work/user/save` away.
- Tests after these changes: 575 passed, 0 failed (`work/runs/s4/tests3.txt`).

Left for later stages:

- The first stage is drawn under a cyan wash, the lower half plain cyan (`work/runs/s4/after_movie_sheet.png`,
  `second_boot_sheet.png`): S5's first item.
- The presents' drop to 7 a second while the movie player starts (above): not explained, not seen since the movie
  plays.
- Not adapted, not called so far: `InitializeVp9Decoder` without a work buffer,
  `GetDecoderImagePoolNativeImageHandle`, `nn::codec::sdk::MakeDecodeImagePreferenceForCompat`.
- Stubs called and unanswered: `nn::web::ShowOfflineHtmlPage` (when "Use" is chosen on the first screen),
  `nn::movie::Initialize`, `IsInitialized`, `Finalize`, `nn::audio::SetDownMixParameterEnabled`, `AddDelay` and the
  delay's setters (the effect is not heard), `GetVoiceNodeId`, `nn::codec::GetOpusDecoderWorkBufferSize`,
  `nn::vi::QueryDisplayBufferMaxResolution`, `nn::hid::GetSupportedNpadStyleSet`, `GetNpadJoyHoldType`,
  `EnableVibrationNxCompatibleMode`, `nn::nfp` (three), `nn::oe::GetDefaultDisplayResolution` and its event.
- The other game's debug and cheat code in `host/hos_main.c`, `host/nn_hid.c` and `host/oot_*.c` is reached only
  through that game's lift hooks or through menu options that are off by default; gating it on the build id is S6's.
- The `nnos*` C wrappers of the SDK (about 140, 20 imported by `main`) have no host functions of their own: safe
  where a wrapper branches to the hooked C++ function, not checked one by one.

### 2026-11-17, S5

Run, with the save of S4 in `work/user/save`: `HOS_INPUT_FRAME_CLOCK=1 HOS_INPUT_SCRIPT="10:A" RUNDIR=s5 work/boot.sh
<name> 45` (title screen, Continue, the first stage by present 900). One frame pass by pass: add `RX_VK_DUMP=1500
RX_VK_DUMP_DIR=<existing dir> RX_VK_DUMP_W=480`; the pictures go to `<dir>/dump_1500` (row 0 on top: upside down for
this game), and the log's `vk: dump` lines give each pass's result (`dump NNN ...: mean, min, max`), its state
(`dump-st`) and its textures (`dump-in`, where `none(0x<handle>)` is a texture the back end has no view of).

Done:

- The cyan wash is gone (`work/runs/s5/d2.txt`, `work/runs/s5/d2/vk_001500.png`: the beach, right colours, 60.0
  presents a second, GPU time 2.7 ms a frame). Cause: the scene's depth buffer is NVN `DEPTH24_STENCIL8`, Vulkan
  `D24_UNORM_S8_UINT` (129), and RADV on AMD has no 24-bit depth format at all (`vulkaninfo`: the format is not
  listed). Its features read 0, so the image was made without sampled usage (and was not a valid image), the passes
  that read the scene's depth got the dummy, and the lighting pass fogged the picture. `image_format_of`
  (`gpu/vk/vk_texture.cpp`) now answers the 32-bit float twin (`D32_SFLOAT_S8_UINT`, `D32_SFLOAT`) where the device
  cannot attach the 24-bit one: the image, its views and the pipeline list's attachment format follow from that one
  rule. The format table (`vk_format`) stays a plain table: two tests read it as text.
- The frame gate (`gpu/vk/vk_replay.cpp` `gate_need_value`) dropped a fence request made while a present was queued.
  This game submits once more after its present and waits for that submit's fence (hand-over order: submit, submit,
  present, submit; 10 s timeout). Where the present is replayed at once (a shot of that present: `RX_VK_SHOT_EVERY=1`
  or 2), the last submit then stood alone at the gate for `RX_VK_FRAME_GATE_MS` (1000): 1.0 present a second
  (`work/runs/s5/f4.txt`; `RX_VK_FRAME_GATE=0`: 57). The request is now honoured with a present queued too: 60.0 with
  a shot of every present (`work/runs/s5/f8.txt`). Whether this is also the S4 stall (7 presents a second while the
  movie player starts) is not checked.
- Slots with no view, looked at: `0x2cb`, `0x48b`, `0x521` are 16x16x16 3D textures (NVN format 0x38) a 2D sample
  instruction reads. `make_view` makes such a view only with `sampler2DViewOf3D`, which RADV does not have
  (`image2DViewOf3D` only): they are sampled as the dummy. None of them is in the dumped frame of the stage; which
  passes read them is not known. `0x55a` / `0x397` (512x512 BC4, 2D) is bound where the lighting pass's program
  declares a 3D sampler (`t19` of dump 022), and handle `0xffffffff` is an unset binding (dumps 015 and 062): both
  get the dummy, and the picture is right with it.

- The two one-frame flashes are gone: 0 flashes in 5040 presents, the beach into the jungle, with a shot of every
  present (`work/runs/s5/g5.txt`). Run: `HOS_INPUT_FRAME_CLOCK=1 HOS_INPUT_SCRIPT="10:A,20:LUP/9000,23:A,26:A,
  30:LRIGHT/2000,33:LUP/10000,36:B,40:A/800,45:LLEFT/2000,48:LUP/8000,52:B/1500,58:LUP/10000" RUNDIR=s5 RX_VK_FLASH=1
  RX_VK_FLASH_DUMPS=0 RX_VK_SHOTS=<dir> RX_VK_SHOT_EVERY=1 work/boot.sh <name> 85` (before: `work/runs/s5/f9.txt`, two
  flashes, `work/runs/s5/f9/flash_sheet.png`: the title screen's blue background black for a frame at present 461 to
  477, and at present 1406, where the beach ends, a frame without the new zone's objects). Cause: the renderer, not the
  game. Its default leaves a draw out of the frame while its pipeline is built, where the targets hold an earlier
  frame's picture (`gpu/vk/vk_draw.cpp`, the `may_skip` branch; the build is a job even when the pipeline cache has
  it, so a warm cache flashes too). The log said so all along: `draws left out (not ready)` read 4.7 a frame in the
  120 presents around the place, 0.0 elsewhere. `host/hos_main.c` now sets `RX_VK_PIPE_SKIP=0` (every pipeline is
  waited for) where the player has not set the switch; `RX_VK_PIPE_SKIP=1` is the renderer's default again. Cost,
  measured with `work/cold.sh` (a fresh folder: no pipeline or program cache, `MESA_SHADER_CACHE_DISABLE=true`):
  cold and left out, 3 flashes (`work/runs/s5/c1.txt`); cold and waited for, 0 flashes, the slowest 120 presents at
  52.9 a second against 59.1 (`work/runs/s5/c2.txt`); warm, no wait measured (0.0 ms a frame).
  The earlier reading here (the game keeps frame data in two copies and one takes the new zone a frame late) was
  wrong. What ruled it out: a log of each recording's age at the submit (temporary, removed; `work/runs/s5/g3.txt`,
  read with `work/agelog.py`). The main thread records one 730 KB buffer a present, the thread `Thread_8091ce68`
  records the 16 buffers it calls and submits; every one of them is recorded in the present that submits it, and the
  lists change once at the zone change (present 1405) and never go back. The game does keep its cached per-object
  lists in two sets used in turn (17 new lists twice at the zone change), and both sets held the new zone.
  The renderer's quick pipelines (`RX_VK_QUICK_MS`, off by default) are the other way to draw such a frame without
  the wait; not tried, as its budget can still leave a draw out.

- The black box at the "Jump" hint is the hint's movie, left out by `HOS_NO_MOVIES=1`, which the helpers set
  (`host/nn_fs.c` OpenFile answers "path not found" for every `.webm` then; log: `fs: OpenFile(aoc1:/mov/GuideMovie/
  Jump.webm): movies are left out (HOS_NO_MOVIES)`). With `HOS_NO_MOVIES=0` the box shows the movie (Kirby jumping on
  a checkered floor), then the check mark, then fades by present 2550; the script needs no change
  (`work/runs/s5x/a2.txt`, `work/runs/s5x/a2_hint.png` against `work/runs/s5x/a3_hint.png`). 480x270 VP9, it loops,
  `video: Stop after 168 submits and 157 acquires`; presents stay 59.5 to 60.3 a second while the player starts, so
  the S4 stall did not show here. Not checked: the other 35 files of `mov/GuideMovie`, colours against a console.
- "One add-on map loads", read literally, is met: `work/dump/romfs` is empty and the add-on title is the whole game's
  data. In `work/runs/s5x/a2.txt`: `aoc: index 1: work/dump/aoc/01004d300c5af001/romfs`, `fs: mounted aoc1:`, 11062
  OpenFile calls on `aoc1:` (3203 found), 14 on `content:` (all not found), and the first stage's maps from it
  (`aoc1:/ubin/Step/Map/Level0/Stage1/Step01/Attr_Attr.bin.cmp` and the rest of `Step01`, `Step02`, the models under
  `aoc1:/gfx/Step/Decor/Map/Level0/Stage1/`). The Switch 2 Edition's extra stages are the `Dlc` names of the same
  romfs (1223 files, 1.53 GB; maps `ubin/Step/Map/DlcLevel0/Stage1` to `DlcLevel8/Stage1`, 13 stages, and
  `DlcArena`). None of those maps has been opened: a Starry stage is entered from the world map, and the game's texts
  say one appears when a world's boss is beaten, so it needs a save past the first world or a long scripted
  play-through. Left for after S6 unless such a save turns up. (2026-11-20: a player's save reached the first one,
  "issue #6" below.)
- A profile in the stage (script `"10:A,20:LUP/9000"`, 60.0 presents a second; `work/runs/s5x/c5.txt`, `c6_all.txt`,
  `c7_main.stacks`; helpers `work/runs/s5x/prof_cpu.py`, `prof_all.py`). The whole process uses 101 to 126% of a
  core over ten threads, none above a fifth: `mkw_vk recorder` 17 to 19, `mkw_vk replay` 16 to 18, `MainThread` 14 to
  15, seven `Thread_8091ce68` workers from 13 down to 2. The render thread's jobs take 2.48 ms of a 16.65 ms frame.
  Of the game threads' CPU samples 77% are lifted game code, 12% the host runtime, 6% libc or the driver, 5% the
  renderer; `f_807eff00` (a bytecode interpreter by its disassembly: 32-bit words, a jump table at 0x809c76a8) holds
  65% inclusive. No hot stub and no costly spin. Small host-side items: the recorder spins idle 0.76 s in 10 s
  against 0.44 s of work; `spin_until_set` (`host/nn_os_sync.c`) 3.4%; futex wakes under `WakeAllConditionVariable`
  3.4% (the virtual cores change hands about 24000 times a second); with `--trace` every NVN call goes through
  `a64_call_miss` (10 to 21% of the workers' samples), so profiles are taken with `TRACE=`.
  Tool notes: `HOS_SAMPLE` is wall-clock (most leaves in libc are waits; `scripts/prof.py` does not split them);
  it cannot reach the workers, which share one name: `HOS_SAMPLE_ALL=<file>` samples every thread while `<file>.go`
  exists; `RX_MAPS=<folder>` tells `scripts/prof.py` where the build's maps are.

- The 3D textures a 2D sample instruction reads, looked at: no change made, the dummy is harmless here. The texture
  is the colour grading's 16x16x16 table (the grading pass `5be22000a0782116` samples it as 3D, rightly). The 2D
  readers are layout programs that name it in an unused third sampler slot: `517266ea5da77cfe` in the stage intro
  (present 726 to 730, one HUD draw) and six programs on the title screen in one run of three. In `517266ea...` the
  sample sits in a block that runs only when the float at c3+4 is not 0, and it was 0 in every such draw of a 62 s
  run (`work/wt2/w/runs/a7.txt`, IR in `work/wt2/w/runs/b4ir/`): the shader never executes the sample. A fix exists
  and is not applied: `work/wt2/item2.diff` (a 2D image holding slice 0, made in `texture_view`, copied again after
  each upload; the copy was pixel-identical to slice 0, the pictures unchanged, 60.0 presents a second). Applied to
  the main tree it failed two tests that compile `vk_texture.cpp`'s functions against their own `Texture`
  (`tests/test_image_view_retry.py`, `tests/test_readback_timeout_source.py`; `work/runs/s5/tests3.txt`), and its
  re-upload and destroy paths were never run: not worth carrying for a sample that is not executed. Apply it, with
  the two fixtures extended, if a dump ever shows a 16x16x16 `none(0x...)` in a draw whose picture is wrong.
- Tests at the end of S5: 575 passed, 0 failed (`work/runs/s5/tests4.txt`).

S5's exit checks: the first level without flashes (met), one add-on map loads (met as written; no Star-Crossed
World stage yet, section 7), a profile (met).

### 2026-11-17, S6

Order: the rename first, so that everything after it was written and tested under the final names. Logs:
`work/runs/s6/`. The work tree as it was before S6 is kept in `work/runs/s6/pre/` (the diff of the tracked files and
the two untracked sources).

**The rename** (`scripts/rename_full.py`; without `--write` it only counts).

- One rule, case by case (`longshot`, `Longshot`, `LONGSHOT`), over the tracked and the untracked files: 2228 places
  in 428 files, 4 files renamed (`gpu/vk/compat/inhale_env.h`, `scripts/inhale_ctl.py` and its two tests). A second
  run finds 0 places.
- Kept, and why: the marks `(longshot)`, `(longshot: ...)`, `(longshot-amd)` on upstream's changes to code it took
  from others (1575); `LONGSHOT_MINGW` and `LONGSHOT_LIGHT_PASSES`, which the vendored a64-kit reads by name (its tree
  hash is checked); upstream's repository and tracker addresses and one launcher issue number; whole files: the
  provenance and credit documents, the readme, this file, the sync script, `third_party/`, the renderer's shader
  sources with their compiled headers (a header names the hash of its source: `tests/test_hdr_encode.py` failed
  until they were left alone), and the other game's item table, where the name is an item of that game.
- One span has an answer of its own: the window's application id was under upstream's domain, and is now the plain
  `inhale`.
- A name of another length breaks lengths written by hand. Thirteen places copied or compared a string holding the
  name with its length as a number (`memcpy(path + n, "longshot_env.txt", 17)`, `strncmp(text, "Longshot crash
  record 1\n", 24)`, `strstr(line, "] longshot ") ... at + 11`): three tests found the first of them
  (`test_crash_record`, `test_env_file`, `test_log_open_failure`, under gcc's `-Werror`), a scan of every string
  holding the name found the rest. The script now moves such a number with its string (`LENGTH`: the first number
  that ends an argument or a sum after the string, where it equals the string's length with or without the end's
  zero); run over the files as they were before the rename it changes exactly those thirteen.
- Where this fork's own text meant upstream by the name (six comments), it now says "upstream": the rule cannot tell
  the two meanings apart, so the text that must keep the name is in the kept files.
- `scripts/sync_upstream.py` builds both sides of Longshot's diff as trees put through the same rule (file names and
  text, blobs written into this repository so that `git apply -3` finds its bases) and applies the diff between
  them. Tried on two throwaway clones: a change to `longshot_env.h` and to `longshot_ctl.py` and a new file arrived
  under the new names with the new text, and a line changed on both sides was left as a conflict.
- Consequences: the environment variables are `INHALE_*` (`INHALE_VULKAN_HEADERS`, `INHALE_SPIRV_HEADERS`,
  `INHALE_JOBS` and the rest), the program is `work/sa/build/inhale`, the saves' default folder is
  `$XDG_DATA_HOME/inhale`, the builder's default work folder `~/.cache/inhale-builder` (no longer shared with a
  Longshot install), and every cache keyed on the old names was built again once. The prefix lists that pass or drop
  `INHALE_` variables now also match the dump variables (`INHALE_WORK`, `INHALE_DUMP`): harmless, the game reads none.

**`nx2/make_game.py`.**

- The game folder: `inhale`, `inhale_vk.so`, `image.bin`, an empty `romfs/`, and `aoc/<title id>/romfs` with the
  data. `host/hos_main.c` takes `aoc` from beside the executable, as it takes `romfs` and `user`, unless `--aoc` or
  `HOS_AOC` names one.
- Changed in the builder: the data check (`ROMFS_NEEDED`: `ubin/Step/Map`, `gfx/Common`, `fdg/Archive.dat`, tested
  on the romfs that holds the data); the package path moves `aoc` into the folder and always makes `romfs`; reuse
  by stamp and `--update` do not unpack again; `--aoc <dir>` and `--game <folder with exefs and aoc>`;
  `--romfs-from` carries `aoc`; the lift and the build get `INHALE_*`; the game's name for folder input comes from
  `main.npdm`'s program id; the texts and button prompts steps, which read the other game's archives, are gone from
  the build; the language list is this game's 13 (the folders of `msg/Kirby15`), in `make_game.py`,
  `host/nn_applet.c` and `gpu/vk/vk_menu_i18n.cpp`.
- Run for real: `make_game.py --nup <package> --out work/game --work work/mg` ends `@@done`, 132 s after the unpack
  (83 s of compiling), 12 GB (`work/runs/s6/make_game1.txt`). `work/game/inhale` with no arguments mounts `aoc1:`
  from the folder and presents 60.0 a second (`game_folder1.txt`; `XDG_DATA_HOME` set to a folder under `work/`, so
  the first-boot script was used). `--update work/game` after later source changes: 10 s, 99 of 455 files compiled,
  no unpack, 60.0 again (`make_game2.txt`, `game_folder2.txt`).
- Left as they are, harmless here: the shader list step (it ends "the shader list was not made: the game will
  compile its shaders as it plays", which is true), the damaged texture check (nothing to find: no `.zs` files),
  sizes in a few messages that are the other game's.

**The hot list and the profiles.** None is in the repository (upstream kept its own out too): they are
`work/hot_funcs.txt`, `work/inhale_pieces.prof` and `work/inhale_vk.profdata`, which `make_game.py` copies into its
work folder and uses when they exist. `work/boot.sh` sets the matching variables, since `nx2/lift.py` and
`nx2/build.py` take them from the environment alone: a lift without `A64_HOT_FUNCS` takes the hot chunk away, and a
build without `RX_PGO` / `RX_VK_PGO` compiles without the profiles again.

- Sampling: `HOS_SAMPLE_ALL=<file> HOS_PROFILE=5`, no call tracing, the S5 walk script; `<file>.go` must be made
  after the stage has started (second 20): made before the start, only `MainThread` is ever sampled (41983 lines of
  one thread; the sampler takes its thread list when it first sees the file).
- `scripts/hotlist.py work/runs/s6/hot2/all.txt <out> 0.95` (since v3.1.1 `scripts/perf.py hotlist <samples> <out> --share 0.95`): 10414 samples of game threads in 725 lifted functions;
  301 functions cover 95% (79 cover 85%). First: `f_807eff00`, the bytecode interpreter of S5's profile. Two faults
  of the tool fixed on the way: on Linux it took the module from the empty entry the linker map gives the `.exe`
  name (0 samples counted), and it appended the other game's decoder functions to every list (now only where the
  build's `gen/hos_image.c` carries that game's build id).
- Lift with the list: `hot functions (A64_HOT_FUNCS): 301 of 301 listed found, in code_hot.c`; `nx2/split_hot.py`
  makes 8 pieces.
- Profiles: `RX_PGO=gen RX_VK_PGO=gen` build, `work/pgo_run.sh` (the walk script; at present 4200 both modules
  write their counters, on the `.dump` files; the instrumented build presents about 25 a second, and the script
  counts presents, so the play is the same), `llvm-profdata merge`: 1310 functions of the hot pieces, 4369 of the
  renderer. The build says `the Vulkan back end: built with the profile ...`; the game side says nothing.
- Measured (`work/cpu.sh <folder with the two binaries> <name>`: the process's CPU seconds by thread between
  presents 1800 and 3000 of a fixed walk, from `/proc`; all runs at 60.0 presents a second; three runs each on a
  quiet machine, `work/runs/s6/cpu_*{7,8,9}.cpu`): before 18.29, 18.30, 18.43; with the hot list 16.87, 16.42,
  16.24 (10% less; the workers `Thread_8091ce68` 10.66 to 8.61); with the hot list and both profiles 16.13, 15.60,
  17.45. The profiles' gain over the hot list is not shown by these numbers (section 7).

**The in-game menu.** The host tells the menu once, before the renderer starts, whether the game is the one the
game-specific rows were made for (`HOS_OPT_OOT_GAME`, 72, through the existing option call: `host/rx_backend.c`,
`gpu/vk/vk_menu.cpp` `row_shown`, `is_oot_row`). Never told (a menu built alone, as the tests build it), every row
shows; no row or string was deleted.

- Hidden for this game, each for a consumer that is only the other game's code: Field of view, Shadow resolution,
  Ultrawide menus, HUD layout, Text speed, Text size, Camera speed, Skip title screen, Skip opening,
  the Debug tab's tools, the ocarina notes of the Controls page, the microphone rows (Audio's Microphone, Microphone
  gain and Test microphone: the ocarina's input streams in host/nn_audio_in.c, which no game code calls); and, read to
  be sure, Render resolution (its values are read by no host code), Upscaler and DLSS model (the chain replaces only the
  other game's programs), Frame generation by (DLSS frame generation needs that upscaler's picture), Game frame rate cap
  and Game speed (the limiter and the time step need the other game's graphics module; measured: a cap of 120 still gives
  60, a cap of 30 gives 30 presents with the same game state each, so half speed; the half speed is not what a later
  build does: "issue #26, a frame rate of 30", below), Disable camera centering.
- A hidden row's saved value is held at its default while the row is hidden (`oot_rows_hold`, for the run only: the
  file keeps its value). Checked with a saved cap of 30: 60.0 presents a second.
- Any game but the other one stays 16:9 (`host/hos_main.c`): told another shape, the renderer stretched the 16:9
  picture. Since issue #20 this game takes the shape too, its cameras hooked (`nx2/kirby_wide.py`), and the Aspect
  ratio row shows again: "issue #20, ultrawide" below.
- Words: "Link" is "the character" in the Walk rows; the Microphone help no longer speaks of the ocarina; the
  Quality preset's and the weak laptop row's help are chosen by the flag, without the hidden rows' names; the
  graphics card message no longer names the other game; the three texts that sent the player to upstream's tracker
  name `tracker.inhale.invalid` (this fork has no tracker). Carried through the 13 language tables where the text
  had entries.
- Kept, generic or half so: Mouse camera (falls back to "as the stick"), Button prompts (names the pad's inputs;
  the game's own icons are the other game's files), Walk mode and speed.
- Seen: `work/runs/s6/menu/*.png` (one picture a tab, in the stage) and `options.txt` (the control bridge's list,
  65 settings). Left: texts that speak of a launcher or a builder application, which this fork does not have
  (`host/hos_crash_dialog.h`, two in `gpu/vk/vk_menu.cpp`); the Controls help names the Button prompts row.

**At the end of S6:** the walk from the beach into the jungle, 0 flashes in 5040 presents with a shot of every
present, on the build with the hot list and the profiles (`work/runs/s6/flash1.txt`); tests 575 passed, 0 failed
(`work/runs/s6/tests2.txt`); `scripts/check_third_party.py`: 13 parts as their notes say.

S6's exit checks: the builder and the folder's program (met), the hot list and a profile measured (met; the hot
list's effect is shown, the profiles' is not), the menu (met for the rows and texts listed; the launcher texts are
left), the rename (met).

### 2026-11-17, after S6: played by hand

The first stage was played in a window, with sound, from `work/game/inhale`.

- Keyboard defaults are this game's (Type A): Space or Enter A, E or the left mouse button B, F X, Q Y, Shift or the
  right mouse button L, Tab Plus (`host/nn_hid.c` `key_default`). The keys were not pressed in a scripted run.
- A hint movie that plays to its end and starts again aborted the game (`nn::diag::detail::AbortImpl`, lr 0x80450168:
  the decoder wrapper in `main` gives back a picture it no longer has). S5 saw a hint movie only until the walk
  finished the hint, before its 5 s were over. Three causes in `host/nn_video.c`, all at a movie's end:
  1. Every acquire after the last submission marked its buffer "last": three "last" pictures, where the player takes
     one and flushes. Now one; later buffers go out not last, their sync not reached.
  2. `RequestSyncPointEvent` for a sync not reached left the event signalled from the buffer's last picture. The
     wrapper's decoder thread then queued such a buffer for the player as a picture; the loop's flush took it back
     (the wrapper's flush at 0x8044f860 releases everything it handed out) and the player's next release aborted.
     The event is now cleared when the request is put off.
  3. A flush kept the buffers' times. The first buffers of the next pass told 4.9 s, the player took its clock from
     them and ran through the 150 pictures in 0.45 s. The times are zeroed at a flush.
  Checked: `work/runs/c1/h.txt`, 120 s with the "Jump" hint up (Kirby walks against a ledge), 17 passes, each 150 pictures 33.3 ms apart,
  none skipped, no abort; the opening movie still ends with `Stop` and the stage starts (`work/runs/c1/first.txt`);
  tests 575 passed. The player's crash came after copying an ability, so at a later hint: the same abort and
  backtrace, that hint itself not replayed. Helpers: `work/runs/c1/run.sh <name> <seconds> <input script>` (the game folder on a copy of the
  player's save, `HOS_VIDEO_LOG=1`), `work/runs/c1/script_b.txt` (the walk that reaches the hint and stays).
  `HOS_VIDEO_LOG=1` now also logs each buffer's release and each sync event request.
- Not looked at: each pass of a looping movie starts with the two buffers as they were (the last pass's final
  pictures) for a frame or two.
- Background music missing in stages and in the scenes drawn by the engine: the software `nn::codec::OpusDecoder`
  family was all stubs. It is now in `host/nn_codec.c`, on the hardware decoder's bodies (not committed; in
  `work/game/inhale` since 14:03). The player heard the music in play afterwards; the check below forced a track.
  - The game's music is 160 Opus streams (`snd/Kirby15/stream/*.opus`, Nintendo header `0x80000001`) and 66
    `.bfstm`. The title's `K15_TitleAndTownNewWorld1` is a `.bfstm`, which is why it always played. The sound engine
    decodes Opus with the software decoder: `GetOpusDecoderWorkBufferSize` twice at start (lr 0x805823ec,
    0x805822d0), then `InitializeOpusDecoder` (48000 Hz, 2 channels, lr 0x80582b0c) and `DecodeOpusInterleaved`
    (lr 0x80582ed8) on the stream thread `Thread_8059dc48`. The hardware family is not called.
  - The first stage's beach has no music by the game's data, so a run that stops there says nothing about the fix
    (the mistake of the first look: "the change alone brings no music"). `yaml/Scn/Step/Map/MapData.bin` names
    `_NO_SOUND` for `Level0/Stage1/Step01` and `Step02`; its `GimmickData` row for both is
    `["_NO_SOUND", "K15_Grassland1"]`, so the music there starts from something in the map, further in than any
    scripted walk has reached. The game's scripts ask for a step's music through `f_8090d740(manager, archive,
    label, ...)` (bindings at 0x8070f074 and after; `f_8090da40` is its sibling); the manager's per-frame update
    `f_8090dd40` starts it with `f_8057f364(startable, handle, label, archive, info)`, and `f_8057b2ec` looks a
    label up. With the save on the beach the only requests are the title's and `_NO_SOUND`.
  - Check: under gdb the stage's `_NO_SOUND` request was rewritten in place to `K15_Cave1` (an Opus stream, same
    length). The decoder is created and decodes (`codec: decode 803 bytes (of 4096) -> 960 samples`), and the audio
    dump is music for the 45 s after: RMS 2500 to 3400 by 4 s windows against about 400 for the beach's waves alone
    (`work/runs/bgm/force1.wav`, `work/runs/c1/bgm1.wav`). With `GetOpusDecoderWorkBufferSize` made to answer 0
    again the stream still starts and decodes: the missing bodies were the cause, not the size. Tests 575 passed.
  - Not checked by a scripted run: a loop point of a `.marker.opus` stream, and the natural start of
    `K15_Grassland1` in the first stage (holding the stick up and jumping stalls in the first clearing,
    `work/runs/bgm/wj1_sheet.png`). The player's report covers the music in play, not these two by name.
  - Method, helpers in `work/runs/bgm/`: `gdb.sh <name> <seconds> <input script> <python file>` runs the game
    folder under gdb on the copy of the player's save; the Python file sets breakpoints on lifted `f_<addr>`
    symbols and writes `<name>.out.txt`. In a breakpoint the guest registers are `((unsigned long*)$rdi)[n]` (lr is
    30) and guest memory is at `0x100000000000 + (addr & 0x7fffffffff)`: the guest space is 39 bits here, and a
    32-bit mask (as in the first look's label script) reads the wrong place for anything on the heap. A host
    function's `hle_<symbol>` body is inlined into `imp_<symbol>` unless `HOS_HLE_STATS=1`: break on `imp_*`.
    gdb does not count a hit when a Python `stop` answers False: log from `stop`. Scripts: `start2.py` (labels of
    every start and lookup; `FUNCS=` picks the functions), `watch.py` (write watch on the manager's label buffer),
    `force.py` (`LABEL=`), `codec.py` (the Opus host functions' first calls; `ZERO=1`), `xyaml.py <file.bin>`
    (HAL's `XBIN` YAML version 6 to JSON: every offset is relative to its own field; node types 1 int, 2 float,
    3 bool, 5 string, 6 map, 7 list).

### 2026-11-17, after S6: far objects at 30 and 15 updates a second

- Report: far animated objects (the Maxim tomato sign across the first stage's village) move at 30 while the game presents
  at 60. Measured first (`work/runs/c1/mask.py`, `reg.py`, `farnear.py`; a shot of each present from the player's save,
  `RX_VK_SHOT_FROM=1500 RX_VK_SHOT_TO=1559`): the tomato and the Waddle Dees beside it change once every fourth present
  (29 of 59 pairs changed, in a burst every fourth), the Waddle Dee near Kirby every present. So the far updates are
  at 15 here, not 30; the cell metric also sees periods of 2 (other objects).
- Cause, in the game's code: each animated object is put in an update level by its squared distance to the camera
  (`main+0x8e2064` on; three cumulative steps in the object's +0x84, +0x88, +0x8c). The dispatch at `main+0x8e2350` does
  level 1 = skip odd frames (`(frame counter [+0x3f4] + object index [+0x38]) & 1`), level 2 = one frame in four
  (`& 3`). Past step 1 an object is level 1 (2 when its sphere is outside the view), past step 2 level 2. With the
  dispatch skipped (an experiment, not kept) the tomato changes in 58 of 59 pairs: this is the whole cause, not the host.
- The Switch 1 60 fps patch (build id D9BA7DB7, three edits): `0x5330d8` and `0x533110` force the main loop's
  per-frame wait count to one vertical sync (frame pacing, already 60 here, not carried over); `0x7f0d1c` turns the step 1
  compare's `b.pl` into a `b`, so objects past step 1 are judged near. The listed addresses are module offsets as they are
  (the `offset_shift 0x100` is not to be added: the words there are `b.eq`, `mul` and `b.pl`, the three sites). The same
  code is in this build (found by the frame-counter dispatch's shape: the counter's offset moved from +0x3e4 to +0x3f4).
- Step 1 alone does not help here: the tomato stayed at one in four (`work/runs/c1/shots_s7c`) because it and its
  neighbours are past step 2. Step 2 skipped as well gives 57 of 59 pairs for the tomato (`shots_s7f`, the built
  game), the near Waddle Dee unchanged. Skipping step 2 goes past what the Switch 1 patch does (a decision of this port, to be confirmed by the
  player's look); the third step (level 3) and the hidden-object level 2 stay the game's.
- Fix: `nx2/kirby_far.py` (gated on main's build id `395fc326...` and on each site's word) writes three branches in the
  lifter's copy of the image before the discovery (`nx2/lift.py`): `main+0x8e21a0` `b.mi` to `nop`, `main+0x8e21f4`
  `b.pl` to `b`, `main+0x8e2180` `b.pl` to `b`. The image the guest reads is the game's. Test: `nx2/test_kirby_far.py`.
  (Not `edit_c`'s text pass: the lifter's other edits are in the instruction stream, and the branch is then gone
  from the lifted C, so no label is left for the skipped path; checked in `work/sa/gen/code_hot_1.c`.)
- Cost, `work/cpu.sh` (20 s of the first stage walking): 18.21 CPU seconds before, 18.43 after; the game's own
  thread 10.24 to 10.56 (that walk is the beach, not the village). In the village run itself (`work/runs/c1/s7b.txt`, `s7f.txt`) both stay at
  60.0 presents a second up to present 1920 and after (the fixed build to 2640).
- Not checked: other stages (their objects have other step values), the game's own scripted cut scenes, whether
  keeping the Switch 1 scope (step 1 only) is wanted somewhere. The player is to look at the tomato spot.

### 2026-11-17, after S6: the microphone rows

- The microphone support is Longshot's Ocarina of Time path (`host/nn_audio_in.c`: the ocarina's input streams), not
  something this game uses. The `sdk` module imports 16 `nn::audio` virtual-input/input-stream functions
  (`ListVirtualInputDevices`, `GetDefaultVirtualInputDevice`, `IsVirtualInputDeviceStreamFormatSupported`, the
  `*InputStream` family and `SetInputStreamGain`); none is referenced anywhere in the lifted image: no call from the
  lifted C and no constant or pointer in the relocated guest image (`work/sa/gen/code_*.c`, `nx2/image.py` `EdenImage.mem`).
  The output thunks do have callers (e.g. `OpenAudioOut`), which is how the difference was checked. `main` imports none
  of the input symbols (only `ListAudioOutputDeviceName` and `SetAudioDeviceOutputVolume`), `GetTrueRawAudioInputDevice`
  is imported by no module, and no run log has an `audio in:` line or an input-stream HLE call under `HOS_HLE_STATS=1`.
- Kept, not deleted, so upstream's (OoT's) fixes to it stay easy to cherry-pick: the menu hides its three rows for this
  game through `is_oot_row` (Microphone, Microphone gain, and the Test microphone action row), so they leave the Audio
  tab, its counts and the control bridge (the two value rows: 65 settings -> 63; the Test row is an action). The saved
  `microphone_device` line is still read and the host still lists devices when the menu opens, but no stream can start:
  the Test row is the only way, and it is hidden.
- Check: `tests/test_mic_rows_hidden.py` (the hiding stays), and the full suite. A menu built alone (the tests) still
  shows the rows, as it shows every row.

### 2026-11-18: the first sync, to Longshot `v3.0.0-rc.7`

- `scripts/sync_upstream.py --to v3.0.0-rc.7` (`544229a2`, 36 commits past the import's base): 204 files changed in
  the imported paths, 191 applied (59 of them new), 13 not applied (12 not tracked here, and the stand-in). Five
  files conflicted, in 8 places, each with one answer: `.gitignore` (both sides), `gpu/vk/vk_api.h` and
  `host/rx_backend.c` (below), and the two checks that assert the interface's version.
- The renderer's interface is version 30 here: Longshot went from 25 to 29 with six new host members, and this
  fork's `origin_lower_left` (26 before the sync) now comes after them, in `MkwVkHost`, in `host/rx_backend.c`'s
  table and in `tests/test_audio_output_devices.py`.
- The rename rule was wrong in two places, found on a trial of this sync and fixed before it:
  `scripts/fsr3_shaders.py` now holds shader text with functions named after Longshot, compiled into headers the rule
  keeps (the file is kept whole), and the mark `(version 26, longshot)` on a member of the interface was renamed (it
  stays). `tests/test_sync_rules.py` has both.
- Longshot now sends things: the crash window's Send posts a crash report, and a launcher's tick sends performance
  statistics, both to Longshot's own services, whose addresses are in `nx2/addresses.ini`. Every key is empty here,
  which turns each use off (`nx2/make_game.py` writes no address into the game folder, `nx2/perf_report.py` has no
  relay). `tests/test_perf_report.py` expects that.
- The stand-in `nx2/oot_patches.py` needed nothing: Longshot's file gained 14 names, and nothing in `nx2/` uses one.
- Checks: `tests/run_all.py` had 19 new failures after the sync. Longshot's own tree at the same revision, checked out
  under `work/` and run on the same machine, fails 16 of them too (45 in all): checks whose source moved on without
  them. Those are left out, with one script and three checks bound to things left out (`PROVENANCE.md` has the
  lists). One was this fork's: `nx2/test_kirby_far.py` named the lift's call, which Longshot reworded; the merge of
  `nx2/lift.py` itself was right. After that: 530 passed, 5 failed, 64 skipped, the five being the ones that fail
  only in the sandbox the checks ran in (a run outside it, `work/runs/s7/tests.txt`, has 0 failed).
- In the game: `work/boot.sh rc7 60 --lift` (the lift with the hot list, the build with the profiles, 0 files
  failed, then 60 s headless without movies or sound): 3599 frames presented, 60.0 a second over the last 5 s, every
  present interval between 15.5 and 17.8 ms (`work/runs/sync-rc7/rc7.txt`). No picture was looked at and nothing was
  played: that is still to do by hand.
- Not looked at: what Longshot's 36 commits change for this game beyond the checks and that run (its new settings
  rows, the fullscreen monitor choice, the crash window).

### 2026-11-18: the nightly sync

- `scripts/sync_nightly.py` does the sync unattended (the sync-upstream skill, section 8): Longshot's clone fetched,
  the agent at work in a clone of this repository (`work/sync/tree`), and `main` moved by fast-forward only when a
  gate the script runs itself passes. A stopped night is kept, never discarded.
- The gate runs the game. `INHALE_WORK` and `INHALE_DUMP` (`nx2/kit.py`) give the lift, the build and the run a work
  folder apart from the one a person builds in, reading the same dump: `work/sync/game`. Measured there on the tree
  at `v3.0.0-rc.7`, with no hot list and no profiles: lift 17 s, build 73 s from an empty object cache (24 jobs),
  then 60 s with `HOS_HEADLESS=1 HOS_AUDIO=0 HOS_NO_MOVIES=1` and a new user folder: 3301 frames presented, 60.0 a
  second over the last 5 s. With the cache filled the three take 81 s together.
- The gate passes the game when it is still running at 60 s and has presented 1800 frames. It does not look at a
  picture and plays nothing: a sync that draws wrong or breaks a level still lands.

### 2026-11-18: the second sync, to Longshot `9af4808f`

- `scripts/sync_upstream.py --to 9af4808f` (66 commits past `v3.0.0-rc.7`), run by the nightly agent in
  `work/sync/tree`: 347 files changed in the imported paths, 315 applied (88 of them new), 32 not applied (31 not
  tracked here, and the stand-in). Five files conflicted, in 7 places, each with one answer: `gpu/vk/vk_api.h`,
  `host/rx_backend.c` and `tests/test_audio_output_devices.py` (the interface, below), `nx2/lift.py` (both sides:
  Longshot's entry hooks, then this fork's `other_game`) and `nx2/make_game.py` (Longshot's new sentence with this
  fork's wording of its end).
- `git apply -3` runs git's rerere when it leaves conflicts. With `rerere.enabled` and `rerere.autoupdate` set (they
  are in this PC's `~/.gitconfig`) and a resolution of the same conflict recorded in the clone's `.git/rr-cache` (a
  trial run to `310e7c9d` the same night had left all five), git writes the recorded resolutions into the files and
  then stops at the index lock it holds itself (`fatal: Unable to create '.git/index.lock': File exists`): the work
  tree is whole, with no conflict marks, and nothing is staged, so `git diff --diff-filter=U` lists nothing and the
  new files are untracked. That night the work tree was compared with a second run in a scratch clone with rerere off
  (the same files, the same bytes but for the five), the five replayed resolutions were read against the rules of the
  sync-upstream skill, and the paths were staged by name. `scripts/sync_upstream.py` does not turn rerere off for its
  `git apply`; it is not changed here.
- The renderer's interface is version 34 here: Longshot went from 29 to 33 (the pose sample's `perf_tracking`, the
  renderer's `nvn_invalidate_quick`, `rumble_test`, seven NFC members), and this fork's `origin_lower_left` comes after
  them in `MkwVkHost` and in `host/rx_backend.c`'s table. Longshot's list of names in
  `tests/test_audio_output_devices.py` now ends at its own `perf_tracking` and is checked as one run from `take_text`,
  so this fork's member is no longer in that list: a line of its own there asserts that it is the last member and the
  last entry of the table.
- Longshot's lift now puts the host's `memcpy`, `memmove`, `memset`, `memcmp`, `strlen` and `strcmp` first in the
  SDK's functions of those names (`nx2/entry_hooks.py`, `host/nn_libc.c`), for any game. In this game's `sdk` it finds
  all six (`entry hooks spliced: 6`), and the game's log says so (`libc: ... are the host's`). `HOS_GUEST_LIBC=1`
  gives the game's own back. It is the one change of this sync known to alter what this game runs.
- Section 13 above is new: Longshot's renderer now points at rules in its own design notes
  (`// doc: docs/design.md#13-frame-generations-presents-as-rules`), which `tests/test_doc_anchors.py` follows, so the
  rules are carried here under Longshot's number, as they are at `9af4808f`. Nothing brings Longshot's later changes
  to them over: `docs/` is not an imported path.
- The stand-in `nx2/oot_patches.py` needed nothing: Longshot's file gained 11 names (the horse's jump, the texture
  heap's compaction), and nothing in `nx2/` uses one. `host/oot_tex_compact.c` is reached only from code those patches
  edit.
- Checks: before the sync `tests/run_all.py` had 0 failed (536 passed, 64 skipped; 590 and 10 with the Vulkan and
  SPIR-V headers given). After it, 12 failed. Five fail in Longshot's own tree at the same revision for the same reason
  (checked out under `work/` and run on the same machine) and are left out, with two more that run only with the
  Vulkan headers and fail in both trees there. Five are bound to things left out (three read Longshot's
  `docs/development.md`, two the text of its `nx2/oot_patches.py`) and are left out with their fixtures, as are eleven
  build outputs of a builder test project that Longshot committed (`tests/builder_workers/obj/`). `PROVENANCE.md` has
  the lists. Two were this fork's to repair: `tests/test_doc_anchors.py` (section 13) and Longshot's new
  `tests/test_share_message_i18n.py`, whose fixture compiles the menu's lookup and needed this fork's rows
  (`menu_i18n_inhale.h`). After that: 556 passed, 0 failed, 79 skipped, and 625 passed, 0 failed, 10 skipped with the
  headers given (`INHALE_VULKAN_HEADERS` and `INHALE_SPIRV_HEADERS`, a folder holding only them; Longshot's own tree
  reads `LONGSHOT_VULKAN_HEADERS`).
- In the game, in the clone's own work folder, no hot list and no profiles: lift 18 s, build 12 s (0 files failed;
  the trial's object cache was there), then 60 s with `HOS_HEADLESS=1 HOS_AUDIO=0 HOS_NO_MOVIES=1`: 3288 frames
  presented, 60.0 a second over the last 5 s, still running at the end. No picture was looked at and nothing was
  played.
- Not looked at: what Longshot's 66 commits change for this game beyond the checks and that run (the Insert menu's
  NFC tab and Rumble row, the log's redaction, long paths, the present queue and frame generation changes).

### 2026-11-18: the release packages

`packaging/` (section 10) built here at `eb25254` plus the packaging changes: `Inhale-x86_64.AppImage` 235 MB,
`Inhale-Setup-x64.exe` 127 MB (its folder 1.1 GB). Each prebuilt its 316 third-party objects with 0 failures.
`tests/run_all.py`: 560 passed, 0 failed, 79 skipped.

- Linux, the AppImage in clean `ubuntu:22.04` and `fedora:latest` containers with no compiler: `--cli --check` on the
  package says "Linux build prerequisites: OK" and accepts it. A whole build in the `ubuntu:22.04` container
  (`--cli --game <.nup>`): `@@times 135 81 -1`, `@@done`. That folder, started on this PC through `--play` with
  `PATH=/usr/bin:/bin` and a clean environment, ran at 60.0 presents a second for 60 s. No picture was looked at.
- Windows, on aubox (Windows 11, RTX 2080 SUPER), as a normal user with no compiler on `PATH`: the silent install
  (`/S`) into `%LOCALAPPDATA%\Programs\Inhale`, with its Start menu shortcut and its "Apps & features" entry. The window's
  own runner (`gui/inhale_builder.Child`) with the installed Python: `--check --game <dump folder>` said "the
  compiler: ...\llvm-mingw (no Visual Studio needed)" and ok. A whole build from the extracted folders (`--game` with
  `exefs/` and `aoc/`) took 306 s, prepared the shaders and ended with `@@done`. This is the first run of both the
  llvm-mingw route and the folder input on a real dump. Started as the window's Play button starts it, in the
  disconnected desktop session, the game ran at 60.0 presents a second. No picture was looked at, because the console
  session is another user's. The silent uninstall left the game folder and removed the install folder, both shortcuts
  and the uninstall key.
- Cancel: the runner's `kill()` during the compile took the build's session from 25 processes to 0 (Linux). The
  Windows path (`taskkill /T`) was not tried.
- Both builds printed a traceback from `nx2/shader_census.py`, which reads `romfs/Pack/ZsDic.pack.zs` (the other game's
  file), then "the shader list was not made". Gone: this game's list is `nx2/kirby_shaders.py`'s now (section 9,
  "issue #1").
- Played by hand (the user): the AppImage's window, a build into the default `~/Games/Inhale`, Play: the game works.
- The release workflow (run 44315474239, from a branch with a commit adding it to the push trigger, dropped after):
  the three jobs passed, and the `nightly` prerelease got `Inhale-x86_64.AppImage` (245 MB), `Inhale-Setup-x64.exe`
  (132 MB) and `SHA256SUMS`. Downloaded, both match the sums; the AppImage carries the hot list and no profiles, and
  its `--cli --check` in a clean `ubuntu:22.04` container accepts the package.
- Not tried: the window clicked through on Windows; Cancel there.

### 2026-11-18: played by hand past the first boss

- The user played the AppImage's build (`~/Games/Inhale`, Linux, RX 7900 XTX, RADV, Mesa 26.2.6) through the first
  world's stages, its boss and several special stages. Nothing else was seen to go wrong.
- With frame generation on, the game hung now and then for a few seconds and then went on. The options file had
  V-Sync on and Frame pacing on (`vsync=1`, `frame_pacing=1`); the multiplier was not noted, and frame generation is
  now off there. No log was kept. Section 13's rules were measured by upstream on NVIDIA under Windows only; this
  is the first report from RADV. Not looked into.

### 2026-11-18: RecompLauncher's manifest and the Windows zip

`packaging/recomplauncher.json`, `Inhale.exe` and `Inhale-Windows-x64.zip` (section 10), checked here at `6d5040d` plus
the changes. `tests/run_all.py`: 561 passed, 0 failed, 79 skipped.

- The manifest validates against RecompLauncher's `schema.json` (`jsonschema`).
- `packaging/linux/docker.sh windows`: `Inhale-Setup-x64.exe` 127 MB and `Inhale-Windows-x64.zip` 270 MB (deflate,
  against the installer's LZMA), with `Inhale.exe` and `recomplauncher.json` at its top. `docker.sh`: the AppImage,
  235 MB, with `recomplauncher.json` at its root.
- Under Wine, from the unpacked zip: `Inhale.exe --cli --help` prints `make_game.py`'s usage; `--cli -c` returns 2,
  `make_game.py`'s own code; `--play <empty folder>` says "no built game" and returns 1. An argument with spaces,
  quotes and a trailing backslash reaches `make_game.py` whole. A non-ASCII argument came through mangled, as it does
  when Wine starts `python.exe` directly too, so that part is not shown either way.
- The AppImage: `--cli --prepare --game <the other game's .nup>` printed `progress` lines, then
  `error This is build e0f3ccfa. Inhale supports build 395fc326.`, and returned 1. It unpacked the whole 26 GB first,
  then removed it. `--play ~/Games/Inhale` started the build there: 59.5 presents a second, the window closed at 25 s.
  With no argument, the window was still up at 15 s.
- The AppImage, as the manifest starts it: `--cli --prepare --game <this game's .nup> --out work/rl/out` returned 0
  in 48 s (the object cache from earlier builds), with 469 `progress` lines on stdout, from `0.000 Reading your game
  files` to `1.000 Done`, and the known `shader_census.py` traceback (section 9, the release packages) on stderr.
  `--play work/rl/out` ran at 60.0 presents a second at 30 s. No picture was looked at.
- Not tried: RecompLauncher itself, and the zip on Windows.

### 2026-11-19: issue #1, the stutter of a first visit

Issue #1 (an RTX 5080 at 4K): "constant microstutters" in the first level, 60 presents a second otherwise. The cause was
the first visit's shader and pipeline compiles. This game sets `RX_VK_PIPE_SKIP=0` (S5: every draw waits for its
pipeline), and a first start had nothing to build ahead of time: no shader list (the census was upstream's and stopped,
section 9, "the release packages") and no shipped pipeline list. A warm folder does not stutter (the user's install: 374
of 412 log windows at 0.00 waits a frame).

Where the game keeps its shaders. The code title's romfs is empty, and the files are in the data title
(`aoc/01004d300c5af001/romfs`). A `.cmp` is a u32 size, then an LZ4 frame. Every stage is a BNSH as upstream's game has
them: the control section (magic `34 12 76 98`, 0xd8 bytes) and the code area it sizes, one program per variation (slot 8
vertex, 40 fragment, 48 compute, 32 an NVN stage 2). `shader_census.py`'s `bnsh_all` reads them unchanged:

- `gfx/**/*.bfres.cmp`: the models, a BNSH for each material shader, 44522 programs;
- `ptcl/**/*.ptcl.cmp`: 8638 programs; `lyt/**/*.arc.cmp` (SARCs, some files in them `.cmp` again): 970;
  `shader/**/*.bfsha` (an FSHA with a BNSH at 0x1000 or 0x2000): 46;
- `ndsr/lower_left.ndsr`: an NDSR in another layout than upstream's (u16 +0x0e the item count, items from +0x10;
  upstream's: u32 +0x0c, from +0x14), with the same item types: 3 graphics programs, 30 compute;
- the executable itself: three BNSHs in `main` (the layouts' common programs, 55 not found elsewhere), read from the
  folder's `image.bin`. No file holds them: the layout archives carry near copies that differ in the control section's
  hash at +0x20 and in the code.

`nx2/kirby_shaders.py` walks these and writes `HKSEED01` (`inhale_shaders.bin`): 54264 programs from 66064 stages,
544 MB, 10-14 s. It runs only for main's build 395fc326. `make_game.py` runs it instead of `shader_census.py` when the
data is a data title's (`data_romfs`), and the "not made again" key covers it and its folders (`CENSUS_READS`).
Coverage: all 636 stages a cold walk dumped (`RX_VK_DUMP_STAGES`), and 5041 of the 5045 stage keys in the user's play
list (past the first boss). `assets/pipeline_states/contrib/` ships two lists: the user's play (9778 pipelines, v0.1.1)
and the walk below (899); 10219 merged.

Measured with `work/cold.sh` (a fresh folder, `MESA_SHADER_CACHE_DISABLE=true`, RX 7900 XTX, RADV, Mesa 26.3.1) on S5's
walk (beach to jungle), `RX_VK_FRAME_TRACE=1`, presents 900 to 4860 (the stage). A development build prepares only with
`RX_VK_PRECOMPILE=1`; a release does it by default.

| run | pipeline waits | wait ms in all | frames over 20 ms (with waits) | slowest 120 presents |
|---|---|---|---|---|
| before (`work/runs/i1/cold0.txt`) | 290 | 832 | 38 (38) | 24.2 ms |
| the list and the user's play list only (`after_play`) | 210 | 101 | 2 (1) | 19.0 ms |
| the list and both shipped lists (`after_both`) | 212 | 3.0 | 21 (0) | 19.1 ms |

- The preparation on the first start: 54264 programs translated in 28.5-30 s on 12 workers, then the shipped list's
  pipelines (9684 and 9732) built into the pipeline cache in 2.9-3.2 s on 16 threads. 262 programs do not translate:
  30 are a network left out on this card, and 232 use an NVN stage 2 (slot 32) that does not lower ("unsupported native
  opcode"). Play never drew one of them (no such key in either list). That was true of this walk only: they are the
  geometry stage's programs, which six mouthful forms draw (section 9, "issue #27"), and all 231 of them translate
  now (the 232nd is a fragment stage that fails for another reason).
- With the user's list only, the zone change still compiled: 145 pipelines in one frame, 100 ms (present 1426). 435 of
  the 875 pipelines the walk used were not in that list. For 419 of them a record of the same stages was there, with
  another blend state (316) or vertex strides (252), so another route or other settings add pipelines that a list does
  not have. The walk's own list is the test route here, so `after_both` measures the release set-up, not how well a
  list carries over.
- `after_both`'s 21 slow frames (20-26 ms, one 49 ms) have no pipeline wait, with the game 2-7 ms and the draws about
  1 ms. They are pacing, not looked into.
- `make_game.py` into `work/i1/game` makes the same list (byte for byte), ships 10219 pipelines, and prints no
  traceback. A second build says "not made again" (0 s). `tests/run_all.py`: 562 passed, 0 failed, 79 skipped (before:
  561, 0, 79).
- Not checked: NVIDIA, Windows, 4K, the issue's GPU (section 7).

### 2026-11-19: the third sync, to Longshot `v3.0.0`

- `scripts/sync_upstream.py --to v3.0.0` (`09cbdd97`, Longshot's first stable release, 68 commits past `9af4808f`),
  run by hand in a worktree: 395 files changed in the imported paths, 365 applied (199 of them new, 90 of those
  `third_party/tracy/`, a new part whose note `scripts/check_third_party.py` accepts), 30 not applied (29 not tracked
  here, and the stand-in). Six files conflicted, in 10 places:
  - `gpu/vk/vk_api.h`, `host/rx_backend.c`: Longshot's `ab_frame` (the A/B's side of a frame, its version 34), then
    this fork's `origin_lower_left`, now version 35. Longshot's new `tests/test_hos_ab.py` asserted that `ab_frame`
    ends `MkwVkHost` and the table; it now finds it one before this fork's member.
  - `nx2/make_game.py`: Longshot's hot list (`hot_list_for`, a committed `assets/profiles/hot_funcs.txt`, which is not
    carried: the build takes a developer's `work/hot_funcs.txt` or none, as before) beside this fork's `npdm_name`
    and prompts, and the environment of nx2/kit.py's names. Longshot's first install now reads the assets while the
    game is translated (`overlap_package_read`); its `read_assets` takes this fork's romfs-or-data-title check and
    moves `aoc/` too. Under that overlap `INHALE_ROMFS` is set before the data title is there (the code title's
    empty `romfs/`); nothing in the lift or the build reads it. `tests/test_make_game_cache.py` has a check of the
    data title arriving beside translation, and Longshot's overlap check expects this fork's message.
  - `tests/test_bound_keys.py`: Longshot's check of the side mouse buttons in the game's menus gives them to X and Y
    here, since this fork's left and right buttons are B's and L's.
  - `nx2/test_leaf.py`: Longshot's timing file beside this fork's `map_rw` and signal handlers.
- The stand-in `nx2/oot_patches.py` gained `touches` (never) and `mentioned_addresses` (none): the lift now asks
  them which functions keep their registers in the context, as Longshot's registers as locals arrive (`A64_LOCAL_REGS`,
  on by default). The 45 other new names are used only by Longshot's checks of its own patches, which are left out.
- Longshot's new marking rule for host writes to guest memory (`hos_guest_copy`, `HOS_WRITTEN`) found this fork's
  built-in font copy in `host/kirby_hle.c`; it uses `hos_guest_copy` now. Its check,
  `tests/test_host_guest_writes.py`, fails in Longshot's own tree at `v3.0.0` (Longshot's `host/nn_nfp.c`,
  `host/hos_main.c`, `host/oot_menu.c`) and is left out.
- `gpu/vk/perf_report.h` had one em dash in a comment (the punctuation rule, `tests/test_hygiene.py`): a colon now.
- Telemetry stays off: the renderer's performance summaries post to `perf_reports=` of the game folder's
  `inhale_version.txt`, which `make_game.py` writes from `nx2/addresses.ini`, whose keys are empty. The Discord
  status has no application id.
- Checks: before the sync `tests/run_all.py` had 561 passed, 0 failed, 79 skipped (no Vulkan or SPIR-V headers given).
  After it, 18 failed; Longshot's own tree at `v3.0.0` on the same machine had 39 failed. Five of the 18 fail there
  too and are left out with the C file one compiles; 13 are bound to things left out (`builder/`, `assets/`,
  `mise.toml`, `.forgejo/`, `scripts/tools.py`, `scripts/check_windows_files.py`, and the text of Longshot's
  `nx2/oot_patches.py`). `PROVENANCE.md` has the lists. After that: 600 passed, 0 failed, 80 skipped;
  `scripts/rename_full.py` 0 places, `scripts/check_third_party.py` 14 parts as their notes say.
- Not run in the game. Changes that alter what this game runs by default, none measured here: registers as locals in
  the lift, lifted stores marking only GPU pages (`RX_MARK_BITMAP`), `nn::os::YieldThread` giving up the virtual core
  only (`HOS_OS_YIELD=1` as before), temporary pipelines for required draws, threaded rendering's Auto by physical
  cores, the correctly rounded FMA on CPUs without FMA3, and the first install's overlapped unpack.

### 2026-11-19: issue #1, dynamic resolution

The question (an RTX 5080 at 4K): "not sure if dynamic resolution is disabled here or not". It was not, and the 4K
output was not a 4K picture. Measured with `RX_VK_PASS_TRACE=1 RX_VK_PASS_TRACE_AT=300` (each pass's size, two frames
every 300 presents) on S5's walk; the scene's size is the colour grading pass's (`5be22000a0782116`).

- At `HOS_OUTPUT_RES=3840x2160` the scene drew at 2560 x 1440 at most, and at 2240 x 1260 and 1862 x 1048 at times
  (1536 x 864 on the title screen). The game's own pass (`272f3b6f806b3a33`, one draw) stretched it to the output
  (`work/runs/i1/dynres4k.txt`). With `RX_VK_TS_SCALE` 0.001, 0.1 or 1 the stage stayed at 2560 x 1440 after the first
  frames of the walk (`dyn_ts0001`, `dyn_ts01`, `dyn_ts1`): the clock the renderer reports does not change the level here.
- Where the sizes come from: data. `basil/ScnCommon.bin` of the data title (an XBIN) holds at 0x97ca0 six docked levels
  as (index, width, height), 2560 x 1440, 2240 x 1260, 1862 x 1048, 1536 x 864, 1280 x 720, 854 x 480, then five sizes
  of another set (1920 x 1080 to 640 x 360) and the load thresholds (1.0, 0.97, 0.88, 0.84, 0.03, 0.95, 0.65). The game
  makes a set of scene targets at each level (`nvnTextureBuilderSetWidth` from `main+0x63e8dc`, 2560 to 1536 wide) and
  steps between them by GPU load. Found by a store probe in the lifted C (each store of 1862 or 854, the function
  logged: `L_8068aa74` copies the list, `main+0x6f9470` and `main+0x899ef4` read it).
- Not the cause, ruled out on the way. (a) The code's own sizes: the graphics system writes 2560 x 1440 into a list of
  six sizes at `main+0x64fbac`, `main+0x65ef80` and `main+0x66e270`, and `main+0x660dc0` clamps to the largest of
  `main+0x9aaa70` (1920 x 1080, 2560 x 1440, 3840 x 2160; mode 3 here). The game takes 3840 x 2160 as its x1
  (`main+0x6611d4` divides by it). Those three constants raised to the output size (`lifter.after`, `work/runs/i1/res_patch/`)
  made the targets 3840 wide, and the passes stayed at 2560 x 1440. With the table scaled they are not needed. (b)
  DLSS: the executable loads every `nvnDlss*` proc (the host answers device integer 0x5A with 0, and `main+0x63e7a0`
  makes a capability bit of it), but no code calls any of them (no use of their GOT slots outside the loader at
  `main+0x63d000`; with 0x5A answered 1 and every DLSS proc logging, none ran). This game has no DLSS route to turn on.
  (c) `HOS_GRAPHICS_SCALE=1.5`: the game does not size its frame by the float.
- The change: `host/kirby_res.c`, called from `nn_fs.c`'s read for each file read (one `(inhale)` block): where the
  bytes read hold the whole table and it is the one known, the six sizes are scaled by the output's width over 2560,
  each side even, when the output is 16:9 and wider than 2560 and at most 3840 (the largest of the game's table). Any
  other output, file or table is left as read. `HOS_DYNAMIC_RES=0` gave all six levels the first one's size: that is
  the default since ("Off by default" below), and `HOS_DYNAMIC_RES=1` the switch. Test: `tests/test_kirby_res.py`.

| run (S5's walk, RX 7900 XTX) | scene sizes seen | presents a second | GPU time a frame |
|---|---|---|---|
| 4K output, before (`dynres4k`) | 2560 x 1440, 2240 x 1260, 1862 x 1048 | 60.0 | 1.8-1.9 ms |
| 4K output, after (`a4k`) | 3840 x 2160, 3360 x 1890 | 60.1 | 2.9 ms (4.2 ms in two windows) |
| 4K, after, `RX_VK_TS_SCALE=1` (`a4k_ts1`) | 3840 x 2160, 3360 x 1890 (the first 1200 presents) | 60.0 | |
| 4K, after, `HOS_DYNAMIC_RES=0` (`a4k_fixed`) | 3840 x 2160 only | 60.0 | 2.9-3.2 ms |
| 2560 x 1440 output, after (`a1440`) | 2560 x 1440, 2240 x 1260 (unchanged) | 60.0 | 1.8-1.9 ms |

- The picture at present 1800 (the jungle) with the table scaled, against the game's 2560 x 1440 stretched: the same
  scene, the fog the game's (`work/runs/i1/ov4k_shots`, `base_shots`). Tried first through `HOS_FS_OVERLAY` with a
  scaled copy of the file (`work/i1/ov`).
- `tests/run_all.py`: 602 passed, 0 failed, 80 skipped (the tree before the change, after the v3.0.0 sync: 601, 0, 80).
  `scripts/rename_full.py` 0 places, `scripts/check_third_party.py` 14 parts.
- Not checked: NVIDIA, Windows, a 4K screen (the runs are headless at 3840 x 2160), an output between 2560 and 3840
  wide, the handheld set of sizes (left as the game's), whether a heavy scene steps down further on a slower GPU, and
  the UI at 4K against 1440p (the layouts are drawn after the scene, at the output's size).

**Off by default (2026-11-19, the same day).** The steps cost sharpness on a PC that has no need of them: in `a4k` the
scene dropped to 3360 x 1890 with the GPU at 2.9 ms of a 16.6 ms frame, and nothing here shows that the level follows
this PC's GPU load (`RX_VK_TS_SCALE` did not move it). So `kirby_read_done` now asks for the fixed size unless
`HOS_DYNAMIC_RES` is set to a number that is not 0, and never in the handheld profile.

- Docked, a 16:9 output wider than 2560 and at most 3840: the scene at the output's size, always.
- Docked, any other output (a 1080p monitor, 21:9): the scene at 2560 x 1440, always. Before, it could step down to
  854 x 480.
- Handheld (the menu's Profile row after a restart, or `HOS_HANDHELD=1`): the file as the game ships it, so the game's
  sizes and steps. This is the choice for a PC too slow for the fixed size.
- `HOS_DYNAMIC_RES=1`: the docked steps back, scaled as above.
- No menu row: the table is read once at the start, the Render resolution row is hidden for this game, and a row would
  offer a help that is not measured. One can be added on `kirby_scn_patch`'s `fixed` argument.

| run (S5's walk, RX 7900 XTX, `work/runs/i1/`) | scene sizes seen | presents a second |
|---|---|---|
| 4K output, default (`d4k`) | 3840 x 2160 only | 60.0 |
| 4K output, `HOS_DYNAMIC_RES=1` (`d4k_steps`) | 3840 x 2160, 3360 x 1890, 2792 x 1572 | 60.0 |
| 2560 x 1440 output, default (`d1440`) | 2560 x 1440 only | 60.0 |
| handheld, default (`hh_after`) | 1920 x 1080, 1600 x 900 | 60.0 |

- Handheld was looked at first, since the patch was taken to reach the six docked levels only. It does not hold. With
  the docked table fixed (`HOS_HANDHELD=1`, 1920 x 1080 output), the scene drew at 1920 x 1080 only in one run
  (`hh_before`, the tree before, `HOS_DYNAMIC_RES=0`), at 1600 x 900 and then 1920 x 1080 in two (`hh2`, `hh3`), and in
  one at 2560 x 1440 for the first 600 presents (the title screen) and 1920 x 1080 after: a docked level's size in
  handheld, larger than its output. That run's log was written over by `hh_after`. With the game's own table
  (`hh_steps`, `hh_steps2`, `hh_after`) handheld showed 1920 x 1080, 1600 x 900 and 1280 x 720, so its set does step
  here, and no docked size in those three runs. Hence the profile is asked (`hos_handheld`, one `(inhale)` line in
  `nn_applet.c`) and the file left as read in handheld, where no `kirby:` line is logged.
- `tests/test_kirby_res.py` failed on the tree before at the unset case, and fails at the handheld case with the
  profile not asked. `tests/run_all.py --strict` with `INHALE_VULKAN_HEADERS` and `INHALE_SPIRV_HEADERS` set: 674
  passed, 0 failed, 10 skipped (Windows, a Vulkan 1.3 device, Unicorn). `scripts/rename_full.py` 0 places,
  `scripts/check_third_party.py` 14 parts.
- Not checked: why handheld drew at a docked size in that one run, and whether it does with the game's own table (a
  level below the first then); a weak GPU, where the fixed 2560 x 1440 at a small output costs most; a window; NVIDIA;
  Windows; the Profile row changed in the menu (the runs set `HOS_HANDHELD`).

**The menu's 4K, on Windows and NVIDIA (2026-11-20).** The player then wrote that 4K chosen in the menu gave the same
picture as 2560 x 1440. The runs above set the output with `HOS_OUTPUT_RES`. These runs set `output_res=` in
`inhale_options.ini`, as the menu saves it, and leave the variable unset. They use S5's walk and the pass trace, as above.

| run (S5's walk) | `output_res=` | scene sizes seen |
|---|---|---|
| Linux, RX 7900 XTX (`work/runs/i1/menu4k`) | 3840x2160 | 3840 x 2160 only |
| Linux, RX 7900 XTX (`menu1440`) | 2560x1440 | 2560 x 1440 only |
| Windows, RTX 2080 SUPER (`work/runs/i1/aubox/menu4k`) | 3840x2160 | 3840 x 2160 only |
| Windows, RTX 2080 SUPER (`aubox/menu1440`) | 2560x1440 | 2560 x 1440 only |

- Each run logged `oe: output resolution` and `kirby: 3D frame` at its size. The Windows runs used v0.2.0's
  `inhale.exe`, which holds `kirby_res.c`, with a test `inhale_vk.dll` built from this tree (the 780M fix, `48eeccd`).
  They were headless, so they had no window.
- So the size reaches the table on both systems and both vendors, from the ini as from the variable. Nothing in the
  code was found to change.
- What is left is on the player's side:
  - The size is read once, at the start (`output_mode` in `nn_applet.c`, `kirby_read_done`). A change closed with
    "Later" applies at the next start only.
  - A window smaller than the screen shows the 4K frame scaled down.
  - The handheld profile keeps the game's sizes.
- The player's log settles it, from a start with 4K chosen. The lines that matter are `oe: output resolution`,
  `kirby: 3D frame`, `vk: swapchain` and `display:`.
- Not checked: a 4K screen, a window or full screen, the menu row changed and Restart now taken (the runs wrote the
  ini before the start).

### 2026-11-19: issue #1, the depth-of-field switch

The ask: "being able to disable depth of field". The game's DoF is `shader/DepthOfField/DepthOfField.bfsha` of the data
title: three programs, one vertex stage of their own (`20c3d9b7a221506d`, in no other `shader/` file) and three fragment
stages, `976a0ce23a971ed0`, `912173d38909e3fd`, `3fe01c0d0629e41f`. Those are the runtime code keys (`vk_shader.cpp`
`code_key`: FNV-1a 64 over the control section's 0xd8 bytes and the code area it sizes), computed from the file with
`kirby_shaders.py`'s walk.

- In play (S5's walk with `RX_VK_SKIP_CODE` set to the three keys, `work/runs/i1/dof_off.txt`) one program has them:
  `0383c5894eee303d` (vertex and `976a0ce23a971ed0`), the composite. It draws once a frame into the scene's HDR target
  (the deferred shading's), reading depth and the half-size blurred targets, after the colour grading's inputs and
  before the bloom. Left out, the target keeps the sharp scene, and every later pass reads the same target: the
  background is sharp, nothing is black or stale (present 1200, the beach's far trees, against a run with it:
  `work/runs/i1/dof_on_shots`, `dof_off_shots`). The two other programs did not run on the walk (cut scenes, not
  tried); leaving them out too is safe, since only DoF reads what they write.
- The row: Graphics, Detail, "Depth of field", On (the game's) or Off; `opts.dof`, saved as `depth_of_field`, out of
  the Quality presets. Hidden only while the other game runs (`kirby_row` in `row_shown`). Off leaves out the draws of
  every program with one of the keys (`gpu/vk/kirby_post.h`, a memo by program as `RX_VK_SKIP_CODE`'s; the call in
  `vk_draw.cpp` right after that block). The row is read at each draw, so it applies at once. The keys are hashes of
  this game's shaders, so another game's programs cannot match them, and they need no build id gate. Texts:
  `menu_i18n_inhale.h`.
- In play with `depth_of_field=0` in the options file (`rowoff`): the far trees sharp, as with `RX_VK_SKIP_CODE`.
  Tests: `tests/test_kirby_post.py` (the keys on made-up code strings, the memo, the call's place, the row's gate).
- Not checked: the row changed in the menu while playing (headless runs), cut scenes, later worlds.

### 2026-11-19: issue #1, what a DLAA-class anti-aliasing would have to work with (research, nothing built)

The ask: "DLAA/DLSS implementation into this game I think would do wonders". The back end's temporal chain
(`vk_temporal.cpp`: DLSS, DLAA, FSR 3.1, FSR 4, XeSS) is fed by the other game only: its upscale pass, its camera in
uniform buffer 3, its jitter (`nx2/oot_jitter.py`). What this game offers, read on a frame of the first stage (present
1500, 2560 x 1440 output; `RX_VK_DUMP=1500`, `work/runs/i1/dump1.txt`; the uniform buffers written whole by a temporary
dump, `work/runs/i1/dump2`, `dump3a`, `dump4`; program keys mapped to `shader/` files through `RX_VK_SKIP_CODE`'s log,
`map1.txt`):

- **No FXAA, no anti-aliasing at all.** `shader/Fxaa/Fxaa.bfsha` (code keys `70a47a2c6cd6f415`, `03a2f72e86791140`) and
  `shader/ToneMapping` never ran on S5's walk, the title to the jungle, 3600 presents (`map2.txt`). The scene is
  supersampled only where the output is smaller than the frame (a 1080p screen). So there is no pass to replace; a
  temporal AA is added, not swapped in.
- **Where it would sit.** The frame's post chain on the scene target (`#358`, R11G11B10 float, the scene's size):
  deferred shading `62830cf22f14b2ae`, the blurs, DoF `0383c5894eee303d`, bloom (`6e78d7ac90a71ceb`,
  `c6179b9128534d74`), then ScreenFilter `5be22000a0782116` (`shader/ScreenFilter`: tone map and the 16x16x16 grading
  table), which writes the tone-mapped picture (0 to 1) back into `#358`. Then Copy `272f3b6f806b3a33` (`shader/Copy`,
  the same program as every blit of the frame) draws `#358` into the window texture (`#1`, RGBA8), and the layouts draw
  after it. So the AA's input is `#358` after ScreenFilter, its output the window texture in place of that one Copy
  draw (told from the others by its target: the presented texture), and the UI stays out of it. The input's size moves
  with the dynamic resolution (section 9, "dynamic resolution"): the history must take a size change, or be reset.
- **Depth.** `#359`, D32S8 (the 24-bit depth's twin, section 9 S5), written by the G-buffer pass and still whole at
  ScreenFilter (the DoF composite reads it just before). Reversed Z: 0 is far, 0.016 the nearest here.
- **The camera.** Uniform buffer c16 (288 bytes), bound in the G-buffer, deferred, DoF, SSAO and ScreenFilter passes:
  +0x00 the projection, row-major, `[1.2063 0 0 0; 0 2.1445 0 0; 0 0 1e-05 0.1; 0 0 -1 0]` (16:9, near 0.1, far
  all but infinite, reversed Z), +0x40 the view as 3 x 4, then the camera's position, the aspect (1.7778), the
  half-angle tangents and the inverses. The CPU writes it each frame (`f_8082e090`, `main+0x80e090`; found by a store
  probe on its address, `0x7f5b5cc000`, which stayed the same over runs) from a camera object, through a 4 x 4 inverse
  (`main+0x84a060`, called from 14 places). Copies of the projection are elsewhere too: c6 +0x20 (written by
  `f_807af840`), c8 +0x40 with the product view x projection at +0x80, and a compute stage's c3 +0x1410. **No
  previous frame's matrix** is in any of them: the host would keep last frame's c16 itself.
- **Motion vectors: none.** The G-buffer is c0 RGBA16F (normals), c1 RGBA8 (albedo), c2 RGBA8, c3 R11G11B10 (light),
  c4 R8_UINT, depth: no velocity target. Camera-only vectors from depth and the two frames' view x projection are what
  FSR 3.1's own-inputs path makes for the other game (`vk_fsr3_inputs.cpp`).
- **Jitter: a site is not settled.** The projection reaches at least three buffers by different writers, so a jitter
  added to c16 alone (C after `main+0x80e0c8` in `f_8082e090`) would jitter the deferred pass's reconstruction and not
  the geometry, which reads c8. The place to add it is where the camera's projection is made, before those copies;
  that function is not found yet (the camera object `f_8082e090` reads is the lead).

What that costs, against the plan's three conditions (depth at the AA's pass, a reachable camera, a place for the
jitter): depth is there; the camera is there, but this frame's only; the jitter has no site yet. And without the game's
own motion vectors, everything that moves on its own (Kirby, enemies, water, particles) gets vectors of the camera's
motion only: with FSR 3.1 AA, XeSS AA or DLAA that shows as ghosting or smearing behind Kirby. A version without jitter
(the AA's history only, no sub-pixel offsets) is possible, and anti-aliases far less.

### 2026-11-19: the picture that stays wrong until `cache/` is deleted

The report: a game folder updated from v0.1.1 to main shows the 3D scene blurred at every start (the HUD sharp),
sometimes with smeared geometry, and deleting `cache/` cures it. The question was which part of the cache has to be
invalidated, how and when. Answer: none by hand. The programs in the cache were translated for the wrong depth mode,
and the fix changes the cache's stamp, so the first start of a fixed build drops them by itself.

Cause. The renderer asks the host for NVN's depth mode when it translates a vertex stage (`vk_shader.cpp`,
`convert_depth_mode = host->depth_minus_w()`), and puts the answer in the program cache's stamp (`translator_stamp`).
The host started with 1, near = -w (`host/nvn_native.c`, `depth_minus_w`: Longshot's game's mode, so that what is
prepared before its device exists comes out right). This game calls `nvnDeviceSetDepthMode` with near = 0. A shader
preparation translates with no game (`--prepare-shaders`, a build's last step) or before the game makes its device (a
start's own preparation), so each of the shader list's 54264 programs got a vertex stage that converts the depth,
z' = (z + w) / 2, and play then drew with them. The log said so at every start: `nvn: the depth mode is not the one the
prepared shaders were made for: their vertex stages draw wrong`. The stamp is read before the game's call, so it
matched and nothing was dropped.

It came with main, not with v0.1.1's cache: v0.1.1 had no shader list (section 9, "issue #1, the stutter of a first
visit"), so nothing was prepared and every program was translated in play, after the game had set its mode.

Runs (RX 7900 XTX, RADV, Mesa 26.3.1; headless; the user's save, which starts in Waddle Dee Town; the folders under
`work/runs/cache1/`, each with the build, the shader list and the shipped pipeline list, `RX_VK_PRECOMPILE=1` as a
release has it; `run.sh <folder> prepare|play <name>`, shots with `RX_VK_SHOTS`):

| folder | cache | programs made | picture |
|---|---|---|---|
| A | v0.1.1's (`work/game/cache`, copied) | `--prepare-shaders`, then play | blurred and dark (`A_p1`) |
| B | empty | `--prepare-shaders`, then play | the same (`B_p1`) |
| E | empty | the start's own preparation | the same (`E_p1`) |
| C | empty, no shader list, nothing prepared | in play | right (`C_p1`) |

- One frame of B and C pass by pass (`RX_VK_DUMP=2000`, `B_d1.txt`, `C_d1.txt`): the depth differs from the first
  depth pass on, and B's is 0.5 + C's / 2 everywhere. The scene's depth has a maximum of 0.5061 in B against 0.0122 in
  C, the shadow map 0.7358 against 0.4717. Every pass that reads depth then goes wrong: the depth of field takes the
  whole scene for far and blurs it all, and the lighting comes out dark. With Depth of field Off the blur goes and the
  rest stays, which is how the row looked like a cause.
- Two suspects that are not it. The player's pipeline state list (`inhale_pipeline_states.bin`, which survives an
  update unstamped): B and E have none and are as wrong as A. The storage buffer pass's pointer answers
  (`IsCbufStorageBufferPointer`, answered from bound buffers, so "no" for everything before the game): with
  `RX_VK_PTR_DIAG=1` the 183 programs C's play translated have the same counts of bound and searched accesses as the
  same keys in a preparation (`C_p1.txt`, `D_prep.txt`).

Fix. `nvn_depth_minus_w` answers the game's own mode until the game sets one: 1 for Longshot's game (by its build id),
0 otherwise. `tests/test_depth_mode_start.py` cuts the three pieces out of `host/nvn_native.c` and checks both games,
the report of a mode that differs, and a call made before anything asked. Before the fix it fails with "the mode before
the game sets one is not the game's".

After it, with the same folders:

- E, whose cache the build before the fix had prepared: `pipeline cache: 4 files made for another translator dropped`,
  `program cache ...: 0 program keys kept`, the preparation again (33.7 s), no depth mode line, and the picture is C's
  (`E_fix1`).
- A from v0.1.1's cache again, state list kept: `--prepare-shaders` (`A_fixprep.txt`: 20345 pipelines, 180 variants by
  their textures), then three starts, with Depth of field On, Off (`depth_of_field=0`) and On again: right each time,
  86404 program keys kept, no depth mode line (`A_fix1`, `A_fix2_dofoff`, `A_fix3_dofon`).
- So an install needs nothing done to it: the stamp holds the mode, and a cache made for mode 1 is another
  translator's to the fixed build. That costs one preparation, and it also drops the right programs a v0.1.1 folder
  made in play, since their file carries the same stamp.
- `tests/run_all.py`: 604 passed, 0 failed, 80 skipped. `scripts/rename_full.py`: nothing to rename.
  `scripts/check_third_party.py`: 14 parts as their notes say.

Not explained: why deleting `cache/` cured it for the reporter. Here a start that prepares by itself (E) was as wrong
as the build's preparation. Programs translated in play are right (C), so a start whose preparation was skipped or
stopped would give the right picture; that was not tried.

Not checked: a window (all runs headless), NVIDIA, Windows, 4K, the Depth of field row changed in the menu while
playing (the option file was edited between starts), the smeared geometry of the second screenshot (not seen in these
runs; a wrong depth in every vertex stage is a likely cause, not a shown one), and the AMD Anti-Lag 2 row (nothing of
it is kept on disk or read by the translator).

For Longshot, which has the same path: the mode the host starts with is one game's, and a game that asks for the other
gets every prepared program wrong with only a log line to show for it. The stamp cannot catch it, because it is read
before the game's call. A game folder could keep the mode the game last set, or the preparation could wait for it.

### 2026-11-19: issue #2, no rumble in the game

The report: the menu's Rumble strength slider shakes the pad, the game never does.

Cause. The game plays its rumble from files (`aoc1:/hidvib/**/*.bnvib`, 340 of them) with a player of its own, not
the SDK's `VibrationPlayer`: a play request (main+0x851240) builds the file's object (main+0x850120), which calls
`nn::hid::ParseVibrationFile`, and plays only when the info's first word (`metaDataSize`) is not 0; each tick
(main+0x84f280, the second "Vibration" thread) reads a sample with `nn::hid::RetrieveVibrationValue` and sends it
with `nn::hid::SendVibrationValue`, which `host/nn_hid.c` has. The lift stubbed the two readers, as it does every
free function of an OS-facing namespace the runtime does not define (`nx2/standalone.py`, `os_facing`): the stub's 0
is a success with the info left zeroed, so no file ever played. Both are plain code in the sdk that reaches no
service.

Fix: the two names are in `LIFTED` (`nx2/standalone.py`), so they run as the SDK has them; the lift then says 135
stubs, not 137. `tests/test_lifted_vibration_file.py` holds it. `make_game.py` lifts again by itself: the file is one
of the translator's, which the lift's key covers.

Checked in the game (headless, `INHALE_DUMP=$PWD/work/dump work/boot.sh rumble_after 90 --lift`: 60 fps, nothing new
in the log), and the two lifted functions called from gdb in that build on two of the game's files:
`ParamatterBlueIcicleLanding.bnvib` gives meta 4, format 3, 200 Hz, 349 samples, no loop, and its first sample (bytes
`01 76 04 9f`) low 0.0039 at 128.8 Hz, high 0.0157 at 313.1 Hz; `RollingLoop.bnvib` gives meta 12, 680 samples, loop
396 to 666. So a byte is amplitude / 255 and frequency 10 x 2^(byte / 32) Hz.

Not shown: a file played in the game. Two scripted walks through the first stage (`work/runs/i2/`) made no play
request at all, before or after the fix, so no run here has the game's own call of the readers or a pad that shook.
Also seen and not explained: a script of the game switches a player's rumble off (the native at main+0x72e8a0, called
every frame) about 2.3 s after the last scripted press, in both walks (presents 4218 and 8122), and on again at the
stage's start. If it follows the pad's activity that is the game's own rule; if it follows something this runtime
reports about the pad, it is a second cause.

### 2026-11-20: issue #4, a crash to desktop in play (not explained), and the record's `guest_trap`

The report: v0.1.1 (`ff044b2a`, the release build) on Windows 10, a Ryzen 3 3200G with its own graphics (4 threads,
the weakest PC this has run on), every setting at its default, closed after 412 s of play. One crash record and the
crash window's report; no log (the game logged to no file).

What the record says. `reason: hos_fatal` on `Thread_8091ce68`, one of the game's seven job workers, with the host
frames `hos_fatal`, `a64_on_trap` (`host/hos_thread.c`), `site_call` (`third_party/a64-kit/rt/a64_rt.c`): a trap of
an indirect branch, to an address with no function. The guest's `lr` 0x80683f38 is in main+0x663ee0 (`f_80683ee0`),
which is the game's `free`:

- it takes the calling thread's current allocator from thread-local storage (`f_8091d0c0`) and calls that one's
  virtual at +80 (slot 10) with the block (`x1` = `x19` = 0x7883eebc00 in the record);
- the allocator here is the game's static default one at 0x82c1fb50: member +352 of the static at 0x82c1f9f0, which
  `f_80681ba0` builds, vtable 0x82bbd520;
- that vtable's slot 10 is `f_8088b848`, a thunk with no frame: the override allocator at +16 if there is one, else
  the base at +8, and a `br` to that one's slot 10.

At the stop `x8` is 0x7ad3071000 and `x2` 0xff000498: a vtable read from heap data, and a target in it that is no
code. So an allocator object that a worker's `free` reached was not an allocator: freed, written over, or not built
yet.

Not known: which object was bad (`x0` is still 0x82c1fb50 at the stop, which the thunk as lifted does not leave so;
the static's vtable may not be the one `f_80681ba0` stores), where in the game it happened, and whether the builds
since v0.1.1 still do it. None of the 12 commits since is aimed at it; the third sync changed `host/nn_os_sync.c`,
`host/hos_thread.c` and the lifter (registers as locals), which can move a race's timing and is no evidence that it
is gone. Not reproduced here, and no fix: the record does not name the cause. Asked of the reporter: the place, how
the game is started (no log file), and a run of the nightly. Worth trying once the place is known: four cores pinned
and a session played by hand.

The stutter of the same report is issue #1's and #3's: v0.1.1 compiles each pipeline when it is first drawn, and the
builds since prepare the shipped lists before the title.

What changed: the crash record now keeps a trap. Its `reason` is a fixed label, never the formatted message
(`host/hos_crash_record.h`), so the trap's text ("indirect jump to an address with no function at 0x...") was in the
log alone, and this report had none. `a64_on_trap` now notes the address and the kind (`host/kirby_trap_note.c`), and
the record has one more line after the guest's backtrace:

    guest_trap: 0xff000498 indirect jump

The kind is one of `trap`, `branch to a non-function`, `indirect call`, `indirect jump`, `svc` and `other`, never the
runtime's text (an svc's has a number formatted into it, and a text this does not know becomes `other`). A fatal that
is no trap has no such line. `tests/test_crash_record.py` holds it with three trapping children. Not checked: the
Windows build's record (the test and the game ran on Linux).

### 2026-11-20: issue #7, shadow resolution

The issue asks for a higher LOD, texture quality and shadow quality. Shadows first, as the Graphics tab's Shadow
resolution row (upstream's, `opts.shadow_res`, option 56, its Auto by the card's memory), which was hidden here as one
of the other game's rows.

**What the game draws.** One square shadow map, a D16 depth target, drawn in three passes a frame (the first clears it:
land, decor, characters, by the names `ParallelShadowMapLand`, `ParallelShadowMapDecorDefault` and
`ParallelShadowMapEffectAndChara` in `basil/ScnCommon.bin`), then blurred twice through two R16 targets of its size
(program `21240c5afa2d2e61`, which the bloom uses too). In the pass trace (`RX_VK_PASS_TRACE=1
RX_VK_PASS_TRACE_AT=300`, S5's walk, `work/runs/i7/base.txt`): 1000 x 1000 in two passes before the stage (presents 300
and 600), 1400 x 1400 at every traced frame of the stage from 900 to 3900. It did not change over the walk: no sign of
`_changeShadowMapSizeAuto` stepping it. Handheld (`HOS_HANDHELD=1`, `hh3.txt`): 980 x 980.

**Where the size comes from.** Data. `basil/ScnCommon.bin` of the data title holds, after the names
`UseCustomShadowMapResolution`, `ShadowMapResolutionConsole` and `ShadowMapResolutionHandheld`, the u32 pair 1400, 980
at 0x173ec40, the only such pair in the dump. Written to 2800 as the file was read (a test build), the stage's map was
2800 x 2800 at every traced frame (`x2800.txt`). The file is read once, whole, at the start, after the renderer has
resolved its Auto (the log's `policy: auto settings` line comes first), so the row's value is known then, and a change
applies after a restart. Not found: the body of `get_CurrentShadowMapResolution` and what
`GetResolutionArrayForShadowMap` holds, so the game's own larger sizes, if it has any, are not known.

**The change.** `host/kirby_shadow.c`, called from `kirby_res.c`'s read hook: the console size becomes 2800 (High,
twice the game's) or 4096 (Highest; the largest side every Vulkan device must allow, so no limit to ask for), never
lower than the file's, and only where the pair is the one known (another version of the file is left, and the log
says so). The handheld size stays the game's. The menu shows the row for this game (`is_oot_row` no longer lists it) and
gives it this game's help and hints when the host says which game runs, as the Quality preset's (`kShadowHelpKirby`,
`hn_shadow_res_kirby`, translated in `gpu/vk/menu_i18n_inhale.h`). Auto keeps upstream's tiers: the game's size on 4 and
6 GB, High on 8 GB, Highest from 12 GB.

**The restart.** The first build of the row said "Applies after a restart" but did not ask for one: the "After
restart" tag and the question on closing the menu come only from rows with `Row::restart` set, given a slot once by
`restart_init`, and upstream's row has it off (the sun's cascades follow it each frame). So, for this game only:

- `menu_option_set`, when the host says which game runs, sets the flag with the help. The host says so in `rx_start`
  before the renderer starts, so the slot is taken.
- The restart compares the size drawn, `menu_shadow_res()` with Auto resolved, not the row's value
  (`inhale_restart_value`, called from upstream's `row_restart_value`; upstream's checks that cut that function stand
  it in with one line). A preset that moves the memory tier under Auto counts; Auto on the game's own size and Game's
  do not differ.
- The start value is the level the game got. `restart_init` runs in `pick_device`, before Auto's tier is known, so its
  value is a guess. `kirby_shadow_read` sends the level it applied (Game's too) through `option_set`
  (`HOS_OPT_SHADOW_RES`), only where the read holds the known pair, and the menu takes it as the slot's start value.
  A file whose pair is not the known one sends nothing, and the start stays the guess.

The other rows were checked the same way, their help against the flag and against what this game reads once:
upstream's table agrees with its help. Output resolution and the Profile (read at the ScnCommon.bin read), GPU
device, Game language and Button prompts take a restart already. Depth of field (each draw), Anisotropic filtering
(the samplers made again) and the controller, mouse and motion rows (polled) apply at once. Shadow resolution was the
only one wrong.

**Measured** (RX 7900 XTX, Mesa, 3840 x 2160 output, S5's walk, `work/runs/i7/l1.txt` to `l3.txt`):

| Level | Map | Video memory (3 targets, 6 bytes a texel) | GPU time a frame | Presents a second |
|---|---|---|---|---|
| Game's | 1400 | about 12 MB | 2.7 ms | 60.0 |
| High | 2800 | about 47 MB | 2.9 ms | 60.0 |
| Highest | 4096 | about 101 MB | 3.2 ms | 60.0 |

Shots at full size (`fshots_l1/`, `fshots_l3/`, present 2400 the same pose in both): no acne and no other new fault on
the ground or the characters; the gain is small, because the game blurs its map, so its edges were soft already: they
are a little tighter. `RX_VK_LOG_CASCADE_BIAS=1` (`bias3.txt`, Highest) logs its first 40 draws only, all the title's
1000 x 1000 map: no depth bias asked (enabled 0, units 0, slope 0); the stage's draws were not reached by it. Whether
the projection snaps to the texel size (shimmer as the camera moves) is not seen in still shots.

**Leads for the rest of the issue, nothing built.** Textures: the game ships one size of each; the Anisotropic
filtering row (up to 16x) already shows for this game. LOD: `LodCullingController`, `UseLodModel`, `IsUseLodCulling`,
`FarDistCullingDist`, `_bf_ViewDistance` and `EffectLodLv` in `basil/ScnCommon.bin`; near `IsUseLodCulling` the same
kind of name-then-value block holds `ActorFadeStartDistance`, `ActorCullingStartDistance`, `DecorFadeStartDistance` and
`DecorCullingStartDistance`, a place to start.

`tests/test_kirby_shadow.py` holds the patch on made-up bytes (each level, the handheld size, another file, a read
that does not hold the pair, bytes not known, a level not known), the call from the read hook, the level told to the
menu only where the known pair was read, the menu's row and texts (their sizes and memory computed from the patch's),
and the row's restart: the flag in this game only, the size drawn compared, the start value taken under `menu_mu`.

### 2026-11-20: coloured discs on a Radeon 780M (AMD's Windows driver)

The report: v0.2.0 on Windows 11, an AMD Radeon 780M (integrated, driver 26.11.2, `0x8001a0`), the first run on AMD's
Windows driver and on an integrated GPU. The first stage's beach is drawn right, with solid red, orange, yellow, green
and white discs over it and a dotted line, all on one straight line through the middle of the picture. The same PC's
RTX 2080 SUPER draws it right, and so do RADV on an RX 7900 XTX and on a Ryzen 9 7900X's integrated graphics.

What it was not, each ruled out by a run:

- The occlusion counts. The game makes no samples-passed report in that frame: its two counter reports are timestamps
  (`nvn: the game reports counter type 0`). `RX_VK_OCC_QUERIES=0` changes nothing.
- The ASTC textures kept as BC3 on an integrated GPU. No draw of the frame samples an ASTC texture; `RX_VK_ASTC_BC_ALL=1`
  on the RX 7900 XTX, the whole integrated policy on RADV (`RX_VK_DEVICE=0`) and "ASTC as RGBA8" on the 780M change
  nothing.
- The player's settings (the 780M's options file on the RX 7900 XTX), NaN tests on bits (`RX_VK_NAN_BITS=1`), native
  fragment shuffles (`RX_VK_FRAG_SHUFFLE_FALLBACK=0`), the driver's optimizer (`RX_VK_NOOPT=1`), every fragment sample
  at level 0 and BC views cut at their 4 x 4 level (two test builds): the discs stay.

What it is. A frame dumped pass by pass on both PCs (`RX_VK_DUMP=1500`) differs first in the scene's target after the
lighting pass: its largest value is 3.4 on Linux and 35,330 on the 780M. At full size the wrong texels are in 8 x 8
blocks every 16 pixels along the picture's diagonal, on one side of it or on both: the blocks that the two triangles
of the pass's full-screen draw share. The lens flare is not at fault: the game's bloom and its flare, made from the
scene, turn each such texel into a disc and a row of ghosts on the line through the centre.

The lighting pass (program `62830cf22f14b2ae`) draws into the scene's target and samples it in the same draw
(`c0:#364`, `t15:#364` in the dump): the G-buffer pass left the light each surface gives off there, and the lit colour
is written over it. The tone map (`5be22000a0782116`) reads and writes the scene the same way. The log had said so on
every PC: `vk: a draw (program 62830cf22f14b2ae) samples targets it writes (mask 0x1, 2560x1440)`. The console's GPU
gives each pixel what was there before the draw; Vulkan leaves such a read undefined, rule 5 of section 4 left the draw
as it was, and AMD's Windows driver is the first seen to answer it wrongly. The 8 x 8 blocks fit a colour target kept
compressed by the GPU, read while one of its blocks is half written; that part is a reading of the picture, not
something measured.

The fix (`gpu/vk/vk_feedback.h`, `gpu/vk/feedback_copy.h`): a draw that samples a colour target it writes is drawn into
a copy of that target. The target is copied into the copy, the draw's pass is begun with the copy's view while the draw
samples the target, which nothing writes then, and the copy is copied back when the draw ends (`feedback::Draw` in
`draw`, on every way out of it). On by default on AMD's Windows driver only; `RX_VK_FEEDBACK_COPY=1` or `0` on any
driver. Upstream has the same undefined read and no fix for it (looked at `08994a9`, 2026-11-20): the rule is in files
of this fork, and `gpu/vk/vk_draw.cpp` has the lines that call it.

Checked, on the 780M, headless over ssh with a test `inhale_vk.dll` built there from the release's sources and this
change (`work/runs/lf/aubox/`):

- before, `base/vk_001500.jpg`: the discs. After, `fix/last.jpg`: none, at present 12,600. The same DLL with
  `RX_VK_FEEDBACK_COPY=0`: the discs again (`fixoff/vk_003000.jpg`).
- the walk from the beach into the jungle (`final/sheet.jpg`, the code as committed): as on Linux, and the log's
  `vk: 2.0 colour targets a frame drawn into a copy` for all of it: the two draws named above and no other.
- the cost, the same view and DLL: GPU time 16.7 ms a frame without the copies, 18.4 with them; 53.7 presents a second
  against 49.6. Four copies of a 2560 x 1440 target a frame. A draw that sampled a copy and wrote the target would need
  two; it needs the sampled view made again on the copy, with its format and swizzle, and the draw's descriptors kept
  from reuse. Not done.

On Linux with `RX_VK_FEEDBACK_COPY=1` (RX 7900 XTX): the same picture, 60 presents a second, 1.9 targets a frame.

`tests/test_feedback_copy.py` runs the rule and the copies' own code against stand-ins for the Vulkan calls (the copy
in, the pass's view, the copy back to the target's level and layer, a copy each for two targets of one draw, what
cannot be copied left alone), and reads the draw for its order. A second reader went through the change cold: two
targets of one draw shared a copy as first written (not this game's case; fixed, and in the test), and a frame dump
reads such a pass's target before the copy back (`gpu/vk/vk_feedback.h` says so). Not modelled by the test: the GPU,
the driver, the parallel replay's threads.

Found on the way: a row added to `gpu/vk/switches.def` does not compile `vk_main.cpp` again here (`nx2/build.py`
`HEADER_EXTS` has no `.def`; upstream's has, a sync brings it), so a build that kept its objects says
`RX_VK_FEEDBACK_COPY is set, and is not a switch of this build` and then obeys it.

### 2026-11-20: issue #6, the crystal overlay drops out for a frame

The report: "texture flickering" in the first Star-Crossed World stage (nightly `5b9dc0c`, an RX 7900 XTX on RADV,
2560 x 1440). In the player's screencast the stage's crystal covering is missing over large parts of the picture for
exactly one presented frame (the floor back to grey paving, the walls back to grey) and right again in the next. The
holes have the shape of 32 pixel tiles. The flash detector's rule run over the screencast finds 5 such frames in 195.
It shows in a jump and, at another place, while the camera turns.

What it was not, each ruled out by a run of the player's at the place (the logs `i6-*.txt` of those runs):

- The render thread, the write-back at a part's end, the mirror, late data, the frame gate: `RX_VK_ASYNC=0`,
  `RX_VK_CHUNK=0`, `RX_VK_MIRROR=0`, `RX_VK_SUBMIT_DELAY_US=3000` and `RX_VK_FRAME_GATE=0` each leave the dropout.
- A draw or a dispatch left out. With the detector and the pass trace on (`RX_VK_FLASH=1 RX_VK_PASS_TRACE=1`,
  `i6-flash2.txt`), a bad frame and its two neighbours have the same passes, draws and dispatches.
- Texel buffers. The tables the covering is drawn from are images, 80 x 45 x 32 and 80 x 45 x 64, written by compute
  dispatches.
- The capture rules (rule 2 of section 4): `RX_VK_MEM_CHECK=1` counts 0 breaks in 28,800 submits.
- Upstream has no fix for it (looked at `89c3d21e`, 2026-11-20).

The frame's order (`work/runs/i6/order1.txt`, `HOS_NVN_SYNC_LOG` and the pass trace). The game has two NVN queues, and
each frame its render thread

1. submits A1 on the first: a chain of tile dispatches, the shadows, the G-buffer, the lighting, the window's blit;
   takes a fence, flushes;
2. submits B on the second: three compute dispatches, of which `6c332c13...` builds the 80 x 45 x 64 grid at
   `0x7f76190000` from lists the CPU wrote, then `2c32cb11...` and `6e448e47...`; takes a fence, flushes;
3. presents, and submits A2 on the first (the exposure passes); takes a fence, flushes.

The main thread then waits for the three fences. No `nvnCommandBufferWaitEvent` passes between the queues, so rule 1
of section 4 had nothing to honour.

The cause. A1's G-buffer draws sample the grid that B writes. The replay runs submissions in arrival order on one
Vulkan queue, so those draws always read the grid of the frame before. On the console the two queues run side by side,
and B's three dispatches are done long before A1 reaches its G-buffer pass. A grid one frame old is wrong against this
frame's lists where the lists change: a jump, a camera turn.

The fix (`host/kirby_queue.c`, and the lines of `host/nvn_native.c` that call it): the first queue's submission is
held, and handed to the replay after the second queue's next one (B, then A1). It also goes before the first queue's
own next submission, and at a present, a queue finish or a sync wait for its own fence. One submitted right after a
present or a finish (A2, which nothing would overtake) is not held. A queue flush hands nothing over: the game flushes the
first queue right after A1. Nothing is held until a second queue has submitted, and the log then names the two
(`kirby: two queues: ...`). A fence taken on the held submission is set to its number at the hand-over, and a wait for
that fence hands over first: a first test build that guessed the number stalled twice for 10 s while loading.
`HOS_KIRBY_QUEUE_ORDER=0` gives arrival order back.

Which waits hand over was settled by two runs. Every wait handing over (the test build, and `work/runs/i6/fix1.txt`)
lets a wait of the main thread for the frame before, falling between A1 and B, send A1 first: arrival order for that
frame. Only the wait for the held one's own fence (`fix2.txt`) stalled five times for 10 s while loading: the main
thread waits for A1's fence first, with A2 still held, and the replay sends a submission's work to the GPU when the
next one follows it (its batched submits), which A2 was until then; `vk: wait for fence 78 (done 77, pushed 79)` is that
wait timing out. A2 handed over at any wait (`fix3.txt`) still stalled at the start in 2 of 6 boots with the render
thread: the main thread handed A2 over just before waiting for it. So A2 is not held at all, and goes at its submit as
before the fix. That still leaves the stall below.

What the fix changes besides the order:

- A held submission is captured when it is handed over, not at its submit (rule 2 of section 4 captures at the
  hand-over): A1 at B's submit, A2 at the main thread's first wait or the next frame's A1. Upstream's `HOS_NVN_HOLD`
  did the same to another game and made it worse; here the runs below show no harm.
- A1's hand-over is made by the render thread at B's submit; the main thread hands over only in a frame without B.
- What the game hands the replay that is no submission (a texture's registration or release, rule 3 of section 4)
  between a held submission's submit and its hand-over gets there before it. The game keeps what a submission names
  until it has waited for its fence, and that wait hands over; nothing wrong was seen. Not looked for beyond that.
- A recording's copy is freed once the replay has passed the submissions made when the game let its memory go
  (`release_copies`, `sweep_overwritten_copies`). A held submission is made and not yet counted by the replay, so
  those two count it (`kirby_queue_pushed`), as they count upstream's held ones.
- The first frame in which the second queue submits is still in arrival order, and a first queue made again at
  another address would no longer be held (the game makes its queues once). The held queue is the one of the first
  submission ever, not one known by name: a start that submitted on the compute queue first would hold the wrong one,
  and the log's line would show it.

Checked:

- A test build that handed B over before A1 behind a switch (`TEMP_I6_BFIRST=1`, not in the tree), played by the
  reporter at every place the dropout had shown, with the detector on: 0 `flash at present` lines in 27,840 presents
  and none seen (`work/runs/i6/user-bfirst.txt`). The same build without the switch: the dropout, seen and detected
  (`user-plain.txt`).
- Headless, the code as committed, S5's walk (`work/runs/i6/fix3.txt`): 60.0 presents a second, 0 polls timed out,
  GPU time 3.2 ms a frame as before, and the pass trace of frame 4200 has B's dispatches (`2c32cb11...`,
  `6e448e47...`) first, where `order1.txt` has them last.
- `tests/test_kirby_queue.py` cuts the six entry points out of `host/nvn_native.c`, compiles them with
  `host/kirby_queue.c` and stand-ins for the replay and the virtual core, and makes the game's calls: the order B, A1,
  the present, A2; a frame without B; two submissions in a row; a wait for the held fence, and for another with A1
  held and with A2 held; a finish;
  every fence its submission's number; the count for the recordings' copies; the switch both ways and
  `HOS_NVN_HOLD=1`. Before the fix it fails with `the replay got "A1 B P A2", wanted "B A1 P A2"`. Not modelled:
  threads (the render thread submits while the main thread waits), timing, the replay, the recordings' copies
  themselves (that their two places use the count is read from the text).
- A second reader went through the change cold and found three things in it as first written. Any sync wait handed
  the held submission over (the paragraph on waits above). The recordings' copies did not count the held submission
  and could be freed under it: counted now. And the third bullet of the list above, which is left as it is. Its
  remarks that stand: a thread can wait for the lock with its virtual core held, for as long as another thread's
  hand-over takes (no deadlock: the core is taken again only after the lock is let go); the held fence is a pointer
  into the game's sync object, written at the hand-over. The rule for A2 was written after that reading and has had
  no second reader.

The stall at the start, fixed: a 10 s stall at the start, with the render thread and batched submits (RADV). Headless boots with
the sync log (`work/runs/i6/v4boot-*.txt`, `v4off-*.txt`), the frame gate on (this tree's default): with the fix 3 of 6
stalled once early (fences 80 to 100, the first frames of the title), without it 1 of 6 (fence 2716, the stage's load).
Each is a wait for the last submission of a frame, `vk: wait for fence N (done N-1, pushed N)`. That submission comes
after the present, so the frame gate holds it until the wait lets it on (`gate_need_value`); the wait then sends the
batched submits to the GPU and waits, and the render thread records the submission after that send. It sends a batch
itself only when the GPU is idle (`batch_gpu_idle`), so the submission stays held until the wait gives up. Before the fix
the work just before the present was B, which is short, and the GPU was mostly idle; now it is A1. Upstream fixed this
(`rec::take_flush_owed` in `ed9495bb`, #1866: "a permanent hang with batched submits on RADV (a held last part with a
waiter)"), inside its recorder's rewrite (#1763, #1866), which a sync brings. With the gate off (`RX_VK_FRAME_GATE=0`)
every boot stalled twice, with the fix and without it (`v4gate0*-*.txt`). Once in the stage, none of the runs stalled.

Removed at the sync to v3.1.1 (2026-11-22), which brings upstream's `rec::take_flush_owed` (#1866), and put back the same
day: upstream's covers only a wait for parts already handed over to the recorder. Every 70 s headless walk then stalled
4-6 times (`vk: wait for fence N (done N-1, pushed N+2): 2`, `1 polls timed out (10334 ms)`: a wait with a 10 s timeout,
counted with the polls as one that timed out), none with `RX_VK_BATCH=0`. A temporary log of the wait's state (once
before its driver wait, then every 0.5 s) showed the order each time: at the wait, f's submit job was still in the
render thread's queue (`pushed` f-1, 2 to 16 jobs queued, nothing held, every part handed over submitted, so
`settle_parts` was met and nothing owed); 0.5 s later the render thread had replayed it and gone idle, 3-6 command
buffers held with `pend.signal` past f, the GPU idle (`batch_tl` at `batch_flushed`), nothing owed. The held part had
come through the recorder's `part_submit`, so putting the stand-in back with its old four lines (the submit's in
`submit_recording` only) did not help (6 stalls). It is back with a fifth line, the same `due` in `part_submit`'s batch
branch, and the owe in `wait_inner` (the wait's body since upstream's `wait` became the timeline line's wrapper):
0 stalls in 3 walks, 60 fps in play. The stand-in's own record follows.

The fix (`gpu/vk/flush_owed_inhale.h`, and the lines of `gpu/vk/vk_replay.cpp` marked `(inhale)` that called it) did
what upstream's does, keyed on fence values instead of its recorder's parts: a wait with a timeout (not a poll, which
comes many times a frame) owes its value before its own send, and the submit that holds that value sends the batch at
once (`FR_WAIT`). A seq_cst fence on each side (the waiter's after it owes, the submitter's after it raises
`pend_held`) makes sure that one of the two sends it. A value already sent is not owed, else every wait for the frame
before's fence would send the next submit alone. As upstream's, only the highest owed value is kept, and a send that
reaches it clears it. The header and its lines go at the sync that brings #1866.

Checked:

- The same headless boots with the fix (`f1boot-*.txt`, `f1off-*.txt`, `f1gate0-*.txt`): no stall in 6 with issue
  #6's fix (was 3), in 6 with `HOS_KIRBY_QUEUE_ORDER=0` (was 1), in 3 with `RX_VK_FRAME_GATE=0` (was two in each). Each
  boot was at fence ~5,960 when its 25 s ran out.
- S5's walk with the render thread on, with the fix and with its lines taken out, twice each, a temporary count of the
  sends by reason in the build (`f1walk-*.txt`, `f1walk-*/frames.csv`). Both walks without them stalled (fences 2708;
  80, 2708, 2736); those with them did not and presented 60.0 a second. Frames 1500 on: p50 16.67 ms, p95 16.96 and
  16.93, p99 17.37 and 17.31, none over 20 ms, as before this fix (`reg-a1-o1`: 16.67, 16.97, 17.21). The batching is unchanged: 2.16 command buffers a
  send against 2.17, about 1.23 sends per fence value either way. The owed sends (29 and 44 in a run, against 6 and 8
  sends for a wait without them) all came before the 6,000th send, in the title and the load: none in play.
- `tests/test_flush_owed.py` compiles a model of the held submits, the two sends and the submit with the header, and
  makes the cases: the stall's order, the other order, a poll, two waiters, a signal past the owed value, a send below
  it, a wait for what is already sent, and a waiter and a submitter racing on two threads 100,000 times. It reads the
  lines' places in `vk_replay.cpp` (since v3.1.1 five: the submit's in `part_submit` too). Before the fix it fails on
  the four places. Each of these breaks it: the
  submitter's fence removed (5 to 6,500 of the 100,000 rounds left the value held), `>=` made `>` or `==`, the owed
  value never cleared, cleared by any send, owed when already sent, owed after the waiter's send, cleared by a send that
  failed. The waiter's fence removed does not break it on x86, where the CAS before it is a full barrier already. Not
  modelled: the wait's later sends, the frame gate, `RX_VK_BATCH_MAX`, the send when the GPU is idle, the recordings'
  timeline, timing.
- A second reader went through the header, the lines and the test cold, and found no fault in the fix. What the test
  lacked (a signal past the owed value, a check that a failed send clears nothing) is in it now. Its remarks that stand:
  a lower waiter is sent only once the highest owed value is held. With the render thread, the higher waiter's
  `gate_need_value` lets that submit on. Where it cannot come (it waits behind a queue stopped at an event wait, with
  `RX_VK_ASYNC=0`; or a wait that gave up leaves a higher value owed), the lower waiter can still wait its 10 s, as
  before the fix. This game makes no event waits between its queues. `vk_timeline_wait` (upstream's) has the same race
  and does not owe: it waits 250 ms at most.

The open point. The test build also kept the virtual core during a hand-over (`hos_vcore_away` was not called), and
`HOS_NVN_HOLD=1`, which has that side effect and the old order, removed the dropout at the jump but not where the
camera turns (`i6-hold.txt`). So the order is proven together with the kept core, not alone. The fix gives the core
up for a hand-over as the imported code does, since keeping it costs frame time where the replay runs on the
submitting thread. Until the code as committed has been played at both places, this is in section 7.

### 2026-11-20: issue #14, the DLC stage bubble shows the Switch's A

The report: "Some controller icons aren't replaced", on the Xbox face. The base game's stage bubble on the world map
(`lyt/Wmap/GateInfo`) shows the face's icon (B, the Xbox button at the Switch A's place; the keyboard face: Space); the
Star-Crossed World stage bubble (`lyt/Wmap/GateInfoDlcStage`) shows the Switch's "A". Both layouts use the
`CmnBtnIcon` part.

The cause, found in the data. `nx2/kirby_prompts.py` redrew the labels only in `lyt/Cmn/BtnIcon/Parts.arc.cmp`, and
`host/prompts.c` served only that path. Four other archives carry a `BtnIconA^t` of their own, 128 x 128 BC5 and
byte-identical to the common one's, and no other label:

- `lyt/Wmap/MarkerDlcStage/Body.arc.cmp`, the DLC stage marker: its copy is the one the DLC bubble draws;
- `lyt/Arena/Entry/Parts.arc.cmp`, `lyt/Cmn/HeroPanel/Parts.arc.cmp`, `lyt/MgameBall/Game/Parts.arc.cmp`.

A layout looks a texture up by name and finds the copy in its own archive first, so those copies were never redrawn.
Found by a scan of every archive of the data romfs (the add-on title's: `lyt`, `font`, `msg`, `ubin` and the rest,
without `gfx`, `snd`, `mov` and `shader`) for a texture named like a label: no other archive holds one. The arena entry,
the hero panel and the ball minigame show the same fault, not seen on screen.

The fix. `kirby_prompts.py` `ARCHIVES` lists the five archives, the common one first; each is written to
`prompts/<face>/<its path>` with its variants beside it (`.var` for `.cmp`), and `redraw` skips a label an archive does
not hold. One the romfs lacks is not written (the common one must be there, as before). `host/prompts.c`
`icon_archives` serves the same five (the key is in lower case: matched without case), and `icons_file` takes the
file's path. The cache file of a set of controls (`cache/prompts/btnicon-<face>-<hash>.cmp`) has the path in its hash,
so two archives on the same controls do not share one; the common archive's cache files of a build before this one
are no longer used.

Checked:

- `nx2/test_kirby_prompts.py`: an archive holding `BtnIconA^t` and a texture that is no label has A's blocks redrawn
  and nothing else (before the fix: `KeyError: 'BtnIconB^t'`); `main` on a romfs of two of the archives writes both
  and their variants (before: `lyt/Wmap/MarkerDlcStage/Body.arc.cmp` not written). It needs the prompts' packages
  (`nx2/prompt_requirements.txt`); without them its cases skip.
- `tests/test_prompt_icon_archives.py` cuts `hos_prompts_romfs` and `icons_file` out of `host/prompts.c`, serves each
  key from a made-up game folder, and checks the face's file at its own path, a cache file for each of two archives
  with variants, and the text font, a mod's own file and another path as before (before the fix:
  `lyt/wmap/markerdlcstage/body.arc.cmp: not served`). With the path left out of the hash it fails on the shared cache
  file.
- The tool on the game's data: each face's five archives written in 16 s; the common archive's files byte-identical to
  the build before the fix; in each of the four others, A's label decodes to the common archive's redrawn one.
- The game, headless, 60 s from the start on the keyboard face with this PC's controls, which are not the defaults
  (`work/runs/i14/boot.txt`, its file opens in `strace.txt`): four of the five archives are read at the start (the
  arena entry, the common one, the hero panel, the ball minigame), each from `prompts/keyboard/<its path>` with its
  variants, and each written to a cache file of its own (four hashes). The DLC marker is read on the world map, which
  the run does not reach. Not seen on screen: the DLC bubble with the face's icon (section 7).

### 2026-11-21: issue #5, microstutter: telling its kinds apart

The reporter of issue #5 says v0.3.0 plays the first level well "aside from some micro stutters". `scripts/frame_hitches.py`
reads a frame trace (`RX_VK_FRAME_TRACE=1`, `logs/inhale_frames.csv`). A frame is slow at 1.25 medians or more. The script
takes each column less its median and gives the frame the cause whose columns grew the most. The causes are pipeline,
translate, upload, memsync and gpu, then the Breakdown's broad parts (game, render, pace, wait_main, wait_render). A frame
is "unexplained" when no cause grew by half its excess. The script also counts a slow frame followed by a short one (the
pacing catching up): the eye sees that as a judder even at a steady 60 fps.

Two warm runs of S5's walk, headless, at 3840x2160 (RX 7900 XTX, RADV), presents 900 to 4860:

| run | p50 / p95 / p99 / max (ms) | slow frames | causes |
|---|---|---|---|
| `work/runs/ms1/warm` | 16.67 / 17.00 / 17.65 / 30.3 | 4 | 4 unexplained, all caught up |
| `work/runs/ms1/warm2` (with `HOS_PRESENT_TRACE`) | 16.67 / 16.90 / 17.26 / 81.1 | 1 | render |

- `warm`: in all four the game's thread kept its time. Its Breakdown sums to about 16 ms and `pace_ms` stays at 12.3. Only
  the render thread's present-to-present time grew (30.3 ms, then 5.2 ms). The render thread's present came late and the
  next one caught up: this is render-thread or present scheduling, not the game's pacer.
- `warm2`: the game's own present 1821 took 80.8 ms (`presents.csv`), 64 ms of it in the renderer's part. The replay's
  buckets were all small (draw 1.2 ms). The log's 600-frame window gave back 48 mirrors (270 MB), which may be the cause,
  but the log has no times to place it. Not explained.
- Neither run repeats the 21 frames of 20-26 ms in issue #1's `after_both`. That run was a cold one with a shot every
  frame (`work/cold.sh`), so its pacing differs.
- `main_cpu_ms`, `main_blocked_ms` and `main_vcore_ms` are 0 throughout this game. The host reads them from the thread
  named `sead::MainThread` (`host/rx_backend.c`), and that name may not be this game's main thread's. Not checked.
- A headless run shows nothing of the display: MAILBOX or IMMEDIATE composition, or a 60 fps game on a display of another
  rate without VRR. PresentMon's `DisplayedTime` (section 13, rule 1) or `shown_ms` (FIFO and `RX_VK_PRESENT_THREAD=1`)
  is needed for that.
- `tests/test_frame_hitches.py` puts a slow frame of each cause into a made-up trace and checks that each is found. It
  fails when the medians are not taken off.

### 2026-11-21: the hitches in play on Windows are pool imports; upstream's import fence

On aubox (Windows 11, RTX 2080 SUPER, driver 621.24), every frame over 40 ms of a 100 s walk after the first level's load
was one or two imports of game memory, on the thread that replays the frame (`vk: pool ... imported in N ms`, then a
`slow submit` of the same time). The log's `vk: import N ms: ... allocate N` lines put all of an import's time in
`vkAllocateMemory`. Each took 20-36 ms whatever its size: 4 MB chunks averaged 28.6 ms, 16 MB 28.7, 64 MB 33.7. The
Radeon 780M on the same PC took 27-36 ms; the RX 7900 XTX on Linux takes under 2 ms. Upstream's #330 explains it: the
driver asks Windows about the pointer, and Windows walks page by page to the end of the run of pages with the same state
and protection, and this game's pools lie in long runs of committed read-write pages. The lazy commit of the game's
regions (`AllocateAddressRegion`, v0.3.0) did not shorten the walk.

Tried and left: `RX_VK_ASYNC_IMPORT=1` moves the import to a thread of its own, but `vkQueueSubmit` then took 22-55 ms
(the driver serialises the two), and frame 2405 stayed at 109 ms. `RX_VK_IMPORT_CHUNK_MB=16` halves the imports and the
hitches but costs about 260 MB of VRAM for the larger mirrors (64 MB: 650 MB).

The fix is upstream's PR #334, which upstream closed unmerged because its own game measured no gain after its lazy heap:
`gpu/vk/import_fence_inhale.h` gives the page after the import's range `PAGE_EXECUTE_READWRITE` for the length of the
call, so the run, and the walk, end with the range; `commit_on_touch` retries a data fault on such a page as on a
read-write one. `RX_VK_IMPORT_FENCE=0` turns it off. Runs of the build with it, the same walk, 1920x1080, frames after 300
(after frame 800 is play, before it the load):

| run | imports of 2 ms or more | their mean | frames > 25 ms | frames > 40 ms | > 40 ms after frame 800 |
|---|---|---|---|---|---|
| 2080, fence off (2 runs) | 112, 114 | 22.0, 23.7 ms | 17, 23 | 14, 16 | 10, 12 |
| 2080, fence on (2 runs) | 4, 2 | 3.4, 4.0 ms | 9, 8 | 6, 6 | 1, 0 |
| 780M, fence off | 62 | 27.5 ms | 541 | 37 | 33 |
| 780M, fence on | 21 | 3.6 ms | 614 | 24 | 19 |

The 780M runs at about 45 fps here, so its count over 25 ms is the frame rate's, not hitches. The frames left on the 2080
are the level's load (frames 690-733, 80-320 ms) and one 109 ms frame of GPU time in one run. Not measured: Intel on
Windows, NVIDIA cards other than the 2080, a long session.

### 2026-11-24: the same walk in another call on the RX 7900 XTX; the fence covers both

A player's report: v0.5.1 stutters on Windows and not on Linux, same PC, same RX 7900 XTX (Windows 11 in a VM with the
card passed through, 8 logical processors, AMD driver 26.10.1 and 26.11.2). The five logs of the install said why: 128
of 133 `vk: slow submit` lines come straight after a `vk: pool ... imported in N ms` line, each session has 120-154
imports with 97-128 of them over 10 ms (mean 14-32 ms), and the `vk: import N ms:` lines put the time in
`commit+properties` (20-34 ms), not in `allocate` (1-6 ms). So the import fence of 2026-11-21 was standing, and around
the wrong call for this driver: it covered `vkAllocateMemory` alone.

A build with a time point between the two halves of `commit+properties`, the fence as released, the same walk headless
at 2560x1440 (123 imports): the commit (`VirtualAlloc`) took 0.04 ms on average and 0.57 at most;
`vkGetMemoryHostPointerPropertiesEXT` took 16.4 ms on average and up to 33.4, 95 of 123 over 10 ms. With a fence around
that call too: 0.07 ms on average, 0.43 at most. So this driver asks Windows about the pointer when it is asked for the
pointer's memory types, and pays the same walk there that NVIDIA's driver, and AMD's for the Radeon 780M, pay in the
allocation.

The fix: `import_pool` makes the fence before `vkGetMemoryHostPointerPropertiesEXT` and it stands until the import
returns, so both calls are behind it (a dma-buf import, tried first on Linux, has none). `RX_VK_IMPORT_FENCE=0` still
turns it off. Two rounds, release DLL and fixed DLL in turn, the same walk, 100 s, driver 26.11.2, frames from 800 on
(play):

| run | imports of 2 ms or more | their mean | slow submits | frames > 25 ms | frames > 40 ms |
|---|---|---|---|---|---|
| v0.5.1 (2 runs) | 114, 114 | 17.6, 17.5 ms | 13, 12 | 11, 12 | 3, 3 |
| fixed (2 runs) | 6, 9 | 2.8, 2.7 ms | 2, 1 | 0, 0 | 0, 0 |

The frames over 25 ms of the v0.5.1 runs are the same eleven in both (2402 to 2638, 35-60 ms; the second run has one
more, 1351, 26.7 ms), and the fixed runs have none there. The first run of the fixed DLL is not in the table: it had 5
imports of 5-13 ms late in the walk, 19 slow submits (the ones read were draw and command time, not imports) and 5
frames over 25 ms, none over 40; the two runs after it did not repeat that, and its cause was not looked into. Not
measured: bare metal (the runs are the VM's), driver 26.10.1 with the fix, the 2080 and the 780M with the longer fence
(their allocation is behind the fence as before; `tests/test_import_fence.py` passed on the VM).

`tests/import_buffer_binding_test.cpp` counts the questions about the pointer made while a fence stood: every
host-pointer import asks for its memory types and allocates behind one fence, and with `RX_VK_IMPORT_FENCE=0` or a CPU
write watch none stands. Before the fix: ``Assertion `!fence_up && fenced_properties == fences && fenced_allocations ==
(fenced ? host_allocations : 0)' failed``.

The fence now stands for the whole import, not for one call, which widens what could already happen: a commit over the
fenced page by another thread (`hos_commit`, `commit_on_touch`'s 64 KB, another import's) gives it read-write back, and
that one import walks again (slow, not wrong; the fence's end copes). With the background imports, off by default
(`RX_VK_ASYNC_IMPORT`, `RX_VK_PREFETCH_CHUNKS`, `RX_VK_BG_IMPORT`), one import's fence can be the first page of a
neighbour's range while that one is asked. Neither was seen.

### 2026-11-21: a shader preparation that the program cache lost (HeyListen c795788f, 8a629e6c)

`inhale_prepared.bin` said what the shaders were prepared for (the translator, the seed, the driver's part), not
whether the program cache still held them. The cache is one file per folder, made again whenever its stamp
(`program_cache_stamp`: the translator and what it is told of the GPU, `RX_VK_WARP64`, a laptop's other GPU with
`RX_VK_DEVICE`) is not the file's. A start under another stamp, closed before its preparation ended, left the usual
start an empty cache under a record that said prepared: nothing was prepared and every program the walk met was
translated in play. Reproduced on this PC (RX 7900 XTX, Linux) in `work/runs/pc1` (`run.sh`): a folder prepared, a start
with `RX_VK_WARP64=1` killed after 12 s (the cache rewritten, 0 of the 86163 keys left), then the tier-2 walk, frames
after 800:

| run | prepared at the start | translation in play | translations waited for | frames > 20.8 ms | > 40 ms | max |
|---|---|---|---|---|---|---|
| prepared, no other start (`A_base`) | no (nothing to do) | 13 ms | 2 | 1 | 0 | 24.8 ms |
| after the cut start, before the fix (`A_before`) | no | 255 ms | 5 | 7 | 4 | 60.0 ms |
| after the cut start, with the fix (`B_after2`) | yes, 27.5 s | 12 ms | 0 | 0 | 0 | 18.5 ms |

This game's programs translate in about 13 ms each, not the other game's 200-400 ms: `scripts/frame_hitches.py` gives
`pipeline` for 6 of the 7 slow frames and `translate` for 1. The fix: the record has a seventh word, the program keys
the cache held when it was written (`prepared_write`), and `prepare_check` prepares again (`PrepareWhy::Cache`, "the
program cache holds N program keys of the M the last preparation left") when the cache holds fewer than half of that,
or none under a record of six words; no program cache is never a reason. A six-word record (every folder before this)
and a cache partly refilled in play under it is not caught: the count starts with the next preparation.

The count opened a second hole, which upstream closed in 8a629e6c: the record was only written again at the end, so a
preparation closed part way left the old one standing, and a cache it had filled past half passed for prepared; the
rest was translated in play. `prepare_run` now removes the record once the seed is open, before it translates; the
next start prepares again, only what the cache does not hold. Not in play (an update with `RX_VK_PREPARE_BACKGROUND=1`):
there the old record's other stamp already prepares again, and `prepare_is_update` needs it to stay an update. Same folder, wiped again with a `RX_VK_WARP64=1` start,
then a usual start killed at 22 s into its preparation, then the walk:

| run | cache at the walk's start | prepared at the start | translation in play | waited for |
|---|---|---|---|---|
| before (`B_before2`) | 70777 keys, the old record (82880) | no | 165 ms | 5 |
| after (`B_after3`) | 66429 keys, no record | yes, 18404 new programs | 15 ms | 0 |

The frames hardly differ here (1 over 20.8 ms before, 14 after, all under 23 ms and given to `game`): the cut cache
still had most of what the walk meets.

### 2026-11-22: issue #15, Kirby and the enemies drawn as a clear shape on Intel Iris Xe

The report: Iris Xe (i5-11320H, TGL GT2, Mesa 26.3.1 ANV), and the same on an i7-1365U with v0.3.1. Kirby and the
enemies drew as an "invisible filter", the ground seen through them. The logs named no cause: no draw skipped, no error.
Of the switches tried in turn on the i7-1365U, the first fixed it: `RX_VK_EQ_BIAS=0`.

Cause. On Intel, upstream turns a colour pass that tests depth EQUAL (and does not write it or blend) into
LESS_OR_EQUAL with a depth bias of -64 (device_policy.h `equal_depth_bias`; tests/test_equal_depth_margin.py has why).
That is a margin towards the camera only where a smaller depth is nearer. This game draws reversed depth: a run here with
a temporary log in `dynamic_state` showed its draws that write depth testing GREATER_OR_EQUAL (`dop` 6), the depth range
0 to 1, and 26 programs whose colour pass tests EQUAL. With LESS_OR_EQUAL such a pass passes everything behind the
depth already drawn, and the ground's colour pass, drawn after the characters, painted over them. The bug shows on
any GPU with `RX_VK_EQ_BIAS=64`: in S5's walk (frame 4800) Kirby is cut in half and the enemy is gone.

Fix (`vk_draw.cpp`, `dynamic_state`, marked `(inhale)`): the margin goes the way the draws that write depth order. A
draw that writes depth with LESS or LESS_OR_EQUAL says smaller is nearer, GREATER or GREATER_OR_EQUAL that larger is;
EQUAL, NOT_EQUAL, NEVER and ALWAYS say nothing. Under reversed depth, the EQUAL pass becomes GREATER_OR_EQUAL with a
bias of +64. Until a draw has said, the margin is upstream's. `tests/test_equal_depth_margin_reversed.py` cuts the
margin out and runs draws through it, both ways. The same walk with `RX_VK_EQ_BIAS=64` and the fix draws frame 4800 as
the run without the margin does.
On the i7-1365U (Iris Xe, Mesa ANV), the `nightly` build of 2964a28 draws Kirby and the enemies with no switch set.

### 2026-11-22: issue #16, local co-op with one controller for each player

Every controller drove Npad No.1. Upstream's `host/pad_sdl.c` ORs every SDL pad's buttons into one state and keeps
the strongest stick of all of them; `host/nn_hid.c` `pads_read` ORs XInput's slots in, `npad_states` gives input only
to id 0 (every other id reads as not connected), `GetNpadStyleSet` answers FullKey for No.1 alone and
`ShowControllerSupport` always answers one player. The game reads No.1 to No.4 and Handheld at the title (each id is
logged once, `hid: the game reads npad ...`), and its Play Co-op asks the applet: it said only one controller was
connected.

The Controls tab's **One controller per player** (`opts.pad_per_player`, `HOS_OPT_PAD_PER_PLAYER` 1001,
`gpu/vk/menu/kirby_coop.cpp`) turns each controller into a player. The open pads that give input are the players in
their slots' order (`pad_sdl.c` `hos_sdl_pad_player`: a Steam stand-in's motion-only twin is no player). That is the
order of connection until a pad is unplugged: the players after it move up one, and a pad plugged in then takes the
lowest free slot. No.1 is the
first pad with the keyboard, the mouse, the scripts and every toggle as before; No.2 and later read their own pad
through the same bindings (`host/kirby_npad.c` `kirby_npad_read`), only with the game in front (or the pads let
through behind other windows) and the Insert menu closed. Each Npad has its own sampling number. The applet answers
the players connected, at most the game's maximum, one in single mode, with No.1 selected; there is no dialog, so a
game asking for more players than are connected is told how many there are. Off is the default: a device that reads
as a second pad (a virtual pad, upstream #1673's held axes) would take the player's own pad to No.2.

Vibration: `vibration_send` hands each handle's value, with its npad id, to `kirby_npad_vibration`, and the plain
motors of each player's pad play that player's (`pad_sdl.c` `rumble_of`). With the row on it also hands the value as it
is to that player's HD rumble and RenHDrum (`hos_sdl_rumble_hd_player`, `rh_push_player`); `vibration_send`'s shared
calls stay, and with the row off they are all that plays.

- HD rumble: `pad_sdl.c` keeps each player's values beside the shared ones (`hd_of`), and the poll encodes a `VIB_HD`
  pad's side bytes from its own player's (`hd_sides_of`) just before `hd_poll`, the test aside.
- RenHDrum: the poll tells it whose each pad is (`rh_pad_player`, -1 with the row off or the pad closed). `feed_to`
  takes who sends: -1 the shared stream, 0 to 7 a player, `RH_ALL` the Test vibration row. A target (the cable's and
  Bluetooth's DualSense, the Steam grips, each Xbox and Switch engine) takes a value when it is who's, so with the row
  off every target is -1's and the shared stream reaches all of them, as upstream has it; with it on, only the pads no
  player owns. Each player's sides go quiet on their own (`at_of`, `quiet_of`), so player 2 stopping silences player
  2's pad alone. The DualSense triggers read their own path's copy of what it was fed (`usb_last`/`usb_fed`,
  `bt_last`/`bt_fed`), not one shared copy, since the cable and Bluetooth can play two players.
- The limit stays: RenHDrum drives one DualSense on a cable, one over Bluetooth and one Steam Controller. A second one
  on the same link already plays its motors (`vib_choose`), and those are per player.

`tests/test_rumble_per_player.py` cuts RenHDrum's routing and `pad_sdl.c`'s per-player HD values and runs them with
stand-ins for RenHDrum's calls: player 2's value reaches its engine alone, the shared one every target with the row off,
a quiet player is silenced alone, the test reaches every pad.

Motion stays the pad used last's (`motion_poll`); XInput, read only when SDL has no pad, stays No.1's.

`tests/test_kirby_npad.py` compiles the applet's and the style set's HLE from `nn_hid.c` with `kirby_npad.c` and
stand-in pads. Before the change it failed on No.2 not connected and on the applet's one player. Not checked here: a
played run with two controllers (this PC has none attached); the issue's reporter is asked to try it.

### 2026-11-23: issues #18 and #19, the scene black in play (v0.4.0)

The reports: v0.4.0 on an RTX 3050 Laptop (NVIDIA 610.64, Windows 11) and an RTX 5080. The title, the movies and the
pause menu drew; in play only the HUD, the particles and the dithered transparent draws showed. The renderer logged no
error, but many lines `vk: page table: pool … is outside its windows: a pointer into it that no bound buffer holds
reads 0`.

Not NVIDIA's: S5's walk on this PC's RX 7900 XTX (RADV) drew the same, from frame 600 (the title's blue background is
gone too). `RX_VK_GP_TABLE=0` brought every frame back.

Cause. The v3.1.1 sync brought upstream's default `graphics_table_loads` (`gpu/vk/vk_coopmat.cpp` `table_loads_wanted`,
`RX_VK_GP_TABLE=1`): the vertex, fragment and compute stages read global memory through the guest page table alone,
not by searching the bound storage buffers. The table covers three windows laid out for upstream's game
(`gpu/vk/page_table_census.h` `kPageWindows`: 64-72 GB, 496-512 GB, 1 TB). This game's pools lie elsewhere, near 2 GB
and between 482 and 492 GB (the census lines), so every load through the table read 0: vertex and lighting data among
them. On any GPU with host memory import and buffer device addresses, which is all of the tested ones.

Fix (`host/hos_main.c`, marked `(inhale)`, beside the `RX_VK_PIPE_SKIP` default): `RX_VK_GP_TABLE=0` unless the player
set it, the storage buffer search of v0.3.1. Moving the windows to this game's pools would also do, but the window
bases are written into the shaders (`spirv_emit_context.cpp` `kGuestPagesBase*`) and into upstream's files around them.
`tests/test_kirby_gp_table.py` cuts the defaults after `hos_options_choose` and `table_loads_wanted`, and checks the
switch the renderer takes: before the fix it printed `FAIL: RX_VK_GP_TABLE unset: the renderer takes 1, wanted 0`.
S5's walk with the fix draws every frame on the 7900 XTX and the Ryzen 7900X's iGPU (RADV), as `RX_VK_GP_TABLE=0` does.
On the Windows PC (Windows 11) the same walk was compared with v0.3.1's, shot by shot
(`scripts/kirby_shot_compare.py`): on the RTX 2080 SUPER (NVIDIA 621.24, #19's driver) the fixed build differs by at
most 18 of 255 in a frame and `RX_VK_GP_TABLE=1` by 50 to 130 in every frame, the scene black as in #18; on the
Radeon 780M (AMD 26.11.2) the fixed build differs by at most 9.

Why the headless runs after the sync did not see it: they counted the fence stalls in the log and nobody looked at the
shots. `.claude/skills/verify` now makes the shots of each run part of the check.

### 2026-11-23: issue #20, ultrawide

The request: 21:9 (2560 x 1080, 3440 x 1440, 5120 x 2160) and 32:9 (3840 x 1080, 5120 x 1440). Before, the host kept
this game at 16:9 (`host/hos_main.c`) and the present fitted the 16:9 picture into the window with bars at the sides.
Upstream's ultrawide (`nx2/oot_wide.py`, `host/hos_wide_ui.c`) hooks its own game only.

**The lead.** Fl4sh9174's 21:9 mod for the Switch 1 game (v1.1.0) changes one size pair, a `mov x8, #0xa14; movk x8,
#0x438, lsl #32` (2580 x 1080) in place of 1920 x 1080, and its notes say the camera takes that ratio and some of the UI
follows; the player picks the emulator's "Stretch to window". Taken as a finding only: its address does not carry over,
and nothing of the mod is in this tree.

**What the pair is here, measured (not the camera).** A probe build put C after each 16:9 size constant of `main` and
rewrote the width to height x 2.3889 under a run-time mask (`work/runs/uw/probe/`), with a log of each 3D camera's
uniform buffer (`main+0x80e2c8`, in `f_8082e090`). One run a site, S5's walk at 3840 x 2160:

| site (after the movk) | size | c16 projection p11 / p00 | c16 aspect field |
|---|---|---|---|
| `main+0x64fbb4` x10 (the six sizes' entries 0-3 and 5) | 2560 x 1440 | 1.7778 | 2.3889 |
| `main+0x64fbb8` x11 (entry 4), `+0x65ef8c`, `+0x65efa4`, `+0x66e278`, `+0x66e27c`, `+0x66a62c`, `+0x66a644`, `+0x5c33a0` | 1920 x 1080, 2560 x 1440, 3840 x 2160, 1280 x 720 | 1.7778 | 1.7778 |

So no pair here moves the cameras. The one that moved anything, entry 5 of the graphics system's six sizes
(`+0xf3d28`), is only c16's aspect field: `f_8082e090` divides its width by its height (`main+0x80e20c`) and stores it
at c16 +0x90.

**Where the camera's ratio comes from.** The camera object holds near, far, the vertical angle (twice) and the aspect at
+0xe0, +0xe4, +0xec, +0xf0 and +0xf4. Two constructors write 16 / 9 there (`main+0x80dd9c`, `main+0x8c0b30`); changed,
the projection stayed 16:9 and +0xf4 went back to 16 / 9. A probe of every `str s, [x, #0xf4]` in `main` found the
writer: `main+0x74de24`, in a projection builder (`main+0x74dd4c`; its twin `main+0x74dc50`) that computes p11 =
1 / tan(angle / 2), p00 = p11 / aspect and stores the aspect. Both are closures that take the camera, the angle, the
aspect (+0x10), near and far from a capture block, and the one caller seen is the game's script interpreter
(`main+0x7d0830` in `f_807eff00`, a `blr` in its opcode dispatch). The 16 / 9 is a script's argument, data rather than
code. The Switch 1 game's pair probably feeds that script there; here it does not.

**The change.**

- `nx2/kirby_wide.py`: C after the builders' load of the aspect (`main+0x74dc80` s9, `main+0x74dd80` s8) and after
  c16's divide (`main+0x80e20c` s0) calls `kirby_wide_aspect` (`host/kirby_wide.c`): an aspect of 16 / 9 becomes
  `hos_wide_ratio`, any other aspect is left, and so is everything at a 16:9 screen (the ratio is 0 there). The vertical
  angle stays the game's: wider sees more at the sides, narrower less. Gated on main's build id and the three words.
- Measured with the probe's switch on: the gameplay camera's c16 went from p00 1.2063 to 0.8977 at p11 2.1445 (the
  ratio 2.3889), and the 45 and 55 degree cameras the same way. A UI camera of the same aspect (`+0x78825dd000` in the
  runs) is not built by these builders and stays 16:9.
- c16's aspect field: with only the projections changed, a run against one with the field at the same ratio differed in
  the moving objects (timing) and by a faint pattern over the whole frame, so some pass reads it. In the game as
  shipped the field always equals the cameras' aspect; the hook keeps it so.
- `host/hos_main.c` (marked `(inhale)`): this game is let through the "16:9 for every game but upstream's" rule when
  `kirby_wide_ok()` (main's build id is the one the lift hooks). It then sets `hos_wide_ratio` and the window's shape
  as for upstream's game, from HOS_ASPECT, the Aspect ratio row or an output of its own shape. Unlike upstream's,
  `hos_wide_squeeze` is 1 and `hos_wide_margin` 0: the renderer's menu sides (`gpu/vk/vk_framegen.cpp` `wide_sides`)
  know a frame without a world by upstream's lighting program alone, so in this game every frame would have had its
  sides blurred.
- The present already stretches the 16:9 window texture to `hos_aspect_ratio` (`gpu/vk/vk_present_rect.h`). The game's
  window textures stay 3840 x 2160.
- The Aspect ratio row is shown again (`is_oot_row`). Ultrawide menus and HUD layout stay hidden: they are
  `host/hos_wide_ui.c`'s, for upstream's layouts.

**The scene at the picture's shape.** With only the cameras changed, the scene stays at 2560 x 1440 (`host/kirby_res.c`
scaled the levels for 16:9 outputs only), so a 3440 x 1440 picture had 2560 columns of detail. Now a picture of its own
shape (`hos_wide_ratio` set, docked) gives the six levels its shape, at least 1440 lines high and at most 3840 x 2160's
pixels (the largest the game was seen to draw): 3440 x 1440 at a 3440 x 1440 output, 3412 x 1440 at 2560 x 1080,
5120 x 1440 at 5120 x 1440, 4450 x 1862 at a 4K output told a 21:9 screen (picture 5120 x 2144). The game's Copy then
draws that scene into its 16:9 window texture, which the present stretches back: the texture is 3840 wide, so it limits
only a 32:9 picture wider than that. The handheld profile keeps the file as read.

| S5's walk, RX 7900 XTX, `work/runs/uw/` | picture | scene (pass trace) | GPU time a frame |
|---|---|---|---|
| `w_3440x1440` | 3440 x 1440, ratio 2.3889 | 3440 x 1440 | 2.5 ms |
| `w_2560x1080` | 2560 x 1080, ratio 2.3704 | 3412 x 1440 | 2.5 ms |
| `w_5120x1440` | 5120 x 1440, ratio 3.5556 | 5120 x 1440 | 3.0 ms |
| `w_a21` (`HOS_ASPECT=2.3889`, 3840 x 2160 output) | 5120 x 2144, ratio 2.3881 | 4450 x 1862 | 3.3 ms |
| `w_3840x2160` (16:9, no ratio) | the game's | 3840 x 2160 | 3.3 ms |

Each ran 90 s without an error; the shots (`shots_w_*`, at the output's size) show the world wider, Kirby and the coins
round. The first runs of the same walks, before the scene change, drew the same pictures from a 2560 x 1440 scene (their
logs were written over by the runs above).

**The HUD, menus and movies are stretched** with the picture: drawn by the game for 16:9 into the window texture, they
widen by the ratio over 16 / 9 (1.34 at 21:9, 2 at 32:9). The mod's notes say the Switch 1 game moves some of its UI
for the ratio; nothing of the kind was seen here, since the layouts take no size that the hooks change. Placing the HUD
at its 16:9 size would mean drawing the layouts into a middle 16:9 of a wider window texture, the work upstream's
`hos_wide_ui.c` does for its game's layouts: not done. The Aspect ratio row's 16:9 gives the game's picture back.

Tests: `tests/test_kirby_wide.py` (the hook's ratio and the projection it makes, 21:9, 32:9, 16:10, other aspects and a
16:9 screen left; the install, none for another build or word), `tests/test_widescreen_shapes.py` (this game takes the
shape only with its hook, with no middle 16:9; before the change it printed `kirby, ratio 2.3889 at 1440: 0x0 0x0 0.0000
0.0000 0.0000, expected 3440x1440 2584x1080 2.3889 1.0000 0.0000`), `tests/test_kirby_res.py` (the scene's shape and
its cap). `tests/run_all.py --strict` with both header folders: 794 passed, 0 failed, 11 skipped.

Before the push (the verify skill, S5's walk at 3840 x 2160, shots compared with the #18/#19 fix's): this PC's RX 7900
XTX (21 of 21 frames, 0 over 30) and Ryzen iGPU (10 of 10, 0 over 30); the Windows PC's RTX 2080 SUPER (81 of 81, 0 over
30) and Radeon 780M (40 of 40, 0 over 30), each run with `HOS_ASPECT=0`. Without it the Windows runs drew a 4:3 picture
(2880 x 2160, ratio 1.3333): the screen an ssh session there reports is 4:3, and the Aspect ratio's default is the
monitor's shape, which this game now takes. They drew it right, as did a 3440 x 1440 run on the 2080 SUPER.

Not checked: a real 21:9 or 32:9 screen, a window (the runs are headless), stages past S5's walk,
the save and photo pictures (whether a picture the game takes of the scene is now wider), and how a 32:9 HUD reads.

**2026-11-23, after the first report: objects at the sides at 15 a second.** The reporter played the nightly at
5120 x 1440: the world was wide, but the enemies beside the middle 16:9 moved at a lower rate. The update levels
("far objects at 30 and 15 updates a second", above) put an object whose sphere is outside the view at level 2 (one
frame in four). `f_80901dc0` (main+0x8e1dc0) makes two kinds of test with `f_80648380` (main+0x628380). The pair at
main+0x8e1ffc and main+0x8e20b0 reads the planes at world+0x210. The pair at main+0x8e21c8 and main+0x8e224c, the one
that gives level 2, reads world+0x300. `f_807bf0c0` (main+0x79f0c0) builds both each frame with the frustum builder
`f_80647680` (main+0x627680: s0 the vertical angle, s1 the aspect, s2 near, s3 far). A probe of the builder's inputs at
5120 x 1440 (`work/runs/w20/probe32.txt`) showed:
- world+0x210 (from main+0x79f448): 80 degrees and an aspect of about 2.12 that follows the camera, so it is already wide;
- world+0x300 (from main+0x79f4a8): 50 degrees and exactly 16 / 9;
- another caller (main+0x7a8080, main+0x7a80dc) builds the same pair for another object.

The fix: a fourth site in `nx2/kirby_wide.py`, C after the builder's first instruction (an `adrp x8`, which leaves s1)
that hands s1 to `kirby_wide_aspect`. Every 16:9 frustum the builder makes takes the screen's ratio; the wide one is
not 16:9 and is left. Measured with a counter on main+0x8e224c's result over S5's walk (`work/runs/w20/cull_*.txt`, a
temporary edit of the lifted C, not kept), 80 000 tests each:

| run | tests judged outside |
|---|---|
| 5120 x 1440, before | 52 756 (66%) |
| 5120 x 1440, after | 41 101 (51%) |
| 3840 x 2160, after (16:9, ratio 0) | 68 351 of 100 000 (68%, as before: 68 331) |

Shots of every present over 60 presents (the beach at present 900 and the forest at 3000) could not show it: the
foliage at the sides changes every present either way, and S5's walk has no enemy beside the middle. Test:
`tests/test_kirby_wide.py` builds a builder of the game's shape with the installed hook and sees a sphere beside the
16:9 view at 32:9 and 21:9, not at 16:9. Before the fix it printed `install: 3 sites, expected 4` and `frustum at
ratio 3.555556: 0 1, expected 1 1`.

Not checked: a stage with enemies at the sides (the reporter's), and the cost of more objects at full rate at 32:9.

**2026-11-23, the HUD, menus and movies at their 16:9 shape.** The same report: menus, dialogs, the HUD and the movies
stretched. They are drawn for 16:9 into the 16:9 window texture, which the present stretches to the picture.

- **Where their projection comes from.** A probe in the renderer of every draw's constants (a temporary edit of
  `probe_draw`) found the layouts' c3 holding an orthographic 1920 x 1080 (2 / 1920, 2 / 1080), in a ring of constant
  buffers at `0x7fdd77xxxx`. A hardware watchpoint on one (gdb, host address `0x100000000000` plus the guest's) caught
  the writer: `f_8061575c` copies a view's matrix there (`f_806029fc` inlined), and the view's (`0x7fc3e11a40`) is set
  by `f_806028e0` (main+0x5e28e0), called from `f_8087a75c` (main+0x85a75c). That function loads a camera's projection
  from its +0x250 as rows (`ld4 {v0.4s-v3.4s}, [x8]` at main+0x85a808), hands it to the view, then sets a 1920 x 1080
  viewport. Every 2D layer's camera passes there, the world's too. The HUD's and the menus' panes are not drawn by the
  ortho alone: most are 2.5D, a perspective camera of the same 16:9 shape (p00 2.537, p11 4.511, at z -2440, so that a
  1920 x 1080 plane fills the screen). All the cameras are one class (vtable `0x82bbcf88`), with the same fields but
  their owner, created by the game's scripts (`f_807eff00`): no screen or vtable to key on.
- **The change.** C after that `ld4` (`nx2/kirby_wide.py` `UI_SITE`, `host/kirby_wide.c` `kirby_wide_ui`): a projection
  whose m11 / m00 is still 16:9 on a picture wider than 16:9 has its first row scaled by 16:9 over the ratio. The world's
  cameras are at the ratio by then and are left. The layouts keep their shape in the middle 16:9 of the picture; the
  window texture stays 3840 x 2160, so at 32:9 the UI has 1920 of its columns for 2560 of the screen's.
  `host/hos_main.c` still tells the renderer a squeeze of 1 and no margin: `wide_sides` (`vk_framegen.cpp`) would blur
  the sides of every frame of this game, as it knows only upstream's world.
- **What stays whole.** Copy (`272f3b6f806b3a33`, the scene into the window texture) takes no layout projection and is
  left. The fades checked (the title's to the stage) are full width. The pause menu's background is not: a capture of
  the whole picture (the frozen scene, cut to 320 x 90 at 5120 x 1440, blurred by `21240c5afa2d2e61`) drawn by
  `c7974d16c805e580` as a 2.5D pane, so the hook narrowed it and the sides showed the scene unblurred. The HUD's frosted
  bars and the title's buttons are the same program on the same capture. They differ in the pane: the layout programs'
  vertex constants (c3 at +528) hold its width, height, left and top (2398 x 1478 at -1199, 739 for the background;
  228 x 80, 80 x 80 for the bars). In the renderer (`gpu/vk/kirby_wide.h`, one block in `vk_draw.cpp` `draw` around
  `dynamic_state`), a draw into a 16:9 target that samples a texture the GPU drew in the picture's shape, whose pane
  covers the whole 1920 x 1080 layout centred, has its viewport widened by the ratio over 16:9 about its centre, while
  this game runs (`menu_oot_rows()` false). A first rule without the pane widened the frosted bars too: wide ghosts of
  them beside the HUD and the title's buttons.
- **Movies.** The hint videos (GuideMovie, 480 x 270) are layout panes and sit with their prompt in the middle 16:9.

| S5's walk and a pause (`work/runs/w20/`) | picture | seen in the shots |
|---|---|---|
| `ui3` | 5120 x 1440 | title, HUD and pause menu round in the middle 16:9; the pause blur full width; no ghost |
| `u21` | 3440 x 1440 (squeeze 74.4%) | the same |
| `mv` (`HOS_NO_MOVIES=0`) | 5120 x 1440 | the hint video in its box, in the middle |

Tests: `tests/test_kirby_wide.py` (the UI hook at 32:9 and 21:9 on both kinds of camera; a world camera, a 16:9 screen
and 16:10 left; five sites), `tests/test_kirby_wide_keep.py` (the block cut from `draw` with the header: the background
widened at 32:9 and 21:9 and the game's viewport given back; a HUD pane, Copy, the other game, 16:9, a texture the GPU
did not draw, a target not 16:9 left; the pane read only after the cheaper checks).

Not checked: dialog boxes, door transitions, the map and the other screens that draw a capture (if one draws it as a
pane over the whole layout it is widened as the pause's; a smaller pane of a capture stays narrowed and samples it at
its 16:9 place), 4:3, and the HUD at the screen's edges (upstream's `hos_wide_ui.c`), not done. The opening movie and
16:10 are in the next part; the wipes into and out of a stage, the loading screen and the stage panel in "the wipes,
the loading screen and the stage panel" below.

**2026-11-25, the cutscene bars and the movies.** The tester's next report at 5120 x 1440 (eight screenshots): menus
and HUD good; a cutscene's black bars at the top and bottom cover only the middle 16:9, the scene showing beside them
(the dialog with Elfilin, the world map's "Natural Plains" intro); the full-screen movies are still stretched over the
whole width, with a round "Skip" over them.

- **Measured** on a first start (no save: three dialogs, `mov/EventMovie/Opening.webm`, then the beach cutscene with
  its bars from about present 6000 to 7700) at 5120 x 1440, with a temporary log in `draw` of every draw's program,
  target, viewport, layout constants and sampled textures, each 240th frame (`work/runs/w20b/vk_draw_probe2.patch`,
  `m1.txt`; not kept), and S5's walk with a pause and with a hint video (`p1.txt`, `p2.txt`).
  - **The movie.** A frame of the movie is two draws into the 3840 x 2160 window texture, viewport 2560 x 1440: Copy
    (`272f3b6f806b3a33`) of the scene target, then `6f37d965729ec917`, four vertices, no blend, sampling the frame's two
    planes (1920 x 1080 and 960 x 540: the player reads the decoder's picture as NV12, `ReadDecoderOutputImageNv12`).
    Both planes are marked uploaded and written by the GPU, so the draw's list of sampled textures has them. It takes
    no layout camera (its c3 is still the last layout's, a 220 x 70 pane's), which is why the UI hook never reached
    it. A hint video (480 x 270) is drawn by the same program into a 480 x 270 target, the frame's own size, and
    layout draws then show that target (the first, `f82ccc8f84f79c52`, into a 484 x 274 one). All six files of
    `mov/EventMovie` are 1920 x 1080 (ffprobe).
  - **The bars.** Each bar is two layout draws into the window texture with one pane, 1920 x 64 at -960, 32 (64 of
    the layout's 1080 lines: 84 of 1440 in the shots), under the narrowed orthographic camera (m00 2 / 3840):
    `4acf6657314c31df` sampling a 1920 x 64 picture and `5cfce03bc8b25357` sampling an 8 x 8 fill, both uploaded.
    `5cfce03bc8b25357` is the program of most plain panes (the HUD's and the title's too), and an 8 x 8 fill is common,
    so neither the program nor the texture tells a bar; the pane does. Of the panes at least 1900 wide seen in these
    runs, the others are whole-layout ones (2398 x 1478 of the pause menu, 1920 x 1080 and 1922 x 1082 fills) and one
    of 1950 x 975 at -975, 0 (`e7dfee2b5914c1d9`, a 488 x 488 picture over the pause menu's lower half).
- **The two rules** (`gpu/vk/kirby_wide.h`, the same block of `draw` in `vk_draw.cpp`), while this game runs on a
  picture wider than 16:9 and the draw's first colour target is 16:9:
  - A pane at least 1920 wide, centred, and at most 135 high (an eighth of the layout: the bars are 64, a 2.35:1
    picture's would be 131) has its viewport widened by the ratio over 16:9 about its centre, as the pause background's.
    The pane is now read for every draw into a 16:9 target but Copy's and the movie program's, which have no pane of
    their own.
  - The movie program's draw into a target that is not of a sampled texture's size has its viewport narrowed by 16:9
    over the ratio about its centre. Copy has drawn the scene target there first, and it is grey (188) while a movie
    plays: a first run with the viewport alone showed grey sides. So the two strips the narrowed viewport leaves of
    the game's are cleared to black, in the pass, before the draw (`vkCmdClearAttachments`; nothing in that pass samples
    the window texture, so the clear is ordered with Copy's write and the movie's).
- **Runs** (`work/runs/w20b/`, RX 7900 XTX, the shots looked at):

| run | picture | seen |
|---|---|---|
| `m1` (before) | 5120 x 1440, first start | the movie over the whole width; the bars over the middle 16:9 only |
| `b5120` | 5120 x 1440, first start | the movie in the middle 16:9, black beside it, "Skip" in its corner; the bars across the picture |
| `b3440` | 3440 x 1440, first start | the same |
| `q1` against `p1` (before) | 5120 x 1440, S5's walk and a pause | title, HUD, pause menu and its blur as before: 32 of 32 frames, each under 4 but one at 14.6 (present 750: the camera's move into the town a little further on, no UI in it) |
| `q2` against `p2` (before) | 5120 x 1440, the first stage | the "Jump" hint video in its box, as before: 31 of 31 frames, the largest difference 1.1 |
| `r169` against `ref169` (before) | 3840 x 2160 | 21 of 21 frames, the largest difference 1.5 |
| `r1610` against `ref1610` (before) | 1920 x 1200 (issue #25) | 21 of 21 frames, the largest difference 2.3 |

- **16:10 (issue #25, "black bars" at 1920 x 1200).** The run's log has `boot: widescreen: picture 1920x1200 ... camera
  ratio 1.6000` and its shots fill the picture with a round world and no bars, as since v0.5.0. But the UI is not as
  the README said: everything the layouts draw ends at about 90% of the width (column 1727 of 1920). The coin counter
  at the top right is cut to a sliver, and the pause menu's blur ends there with the sharp scene beside it. The same
  in the tree before this change and with the Resolution row at its default (`ref1610`, `d1610`). 90% is 16:10 over
  16:9, so a size taken from the scene's shape is the first suspect (a scissor or a viewport of 2304 of the window
  texture's 2560). Not looked at further and not fixed here: the next part.

Tests: `tests/test_kirby_wide_keep.py` runs the block once a picture (32:9, 21:9, 16:9, 16:10, 4:3): a bar by either
program widened, the movie narrowed with its two strips cleared (and with a viewport of 0 x 0), and left: a HUD strip,
the 975-high pane, a bar not centred, a bar's constants under Copy or in a target not 16:9, a hint video with a bar's
constants still bound, the other game. Before the fix it printed `32:9: FAIL: a cutscene bar: its viewport wider by the
ratio over 16:9 about its centre` (twice) and `32:9: FAIL: a full-screen movie: its viewport narrower by 16:9 over the
ratio about its centre`, the same at 21:9, and with the viewport alone `32:9: FAIL: the movie's sides: the two strips
beside it cleared to black`.

Not checked: the other five files of `mov/EventMovie` and the bars of later cutscenes (the dialog with Elfilin and the
world map's intro of the report: the rule takes any bar of that pane, but no run reached them); a strip of a menu as
wide as the layout and at most 135 high, which the rule would widen with its picture stretched (one seen since, the
stage's name on the loading screen: "the wipes, the loading screen and the stage panel" below); the full pane behind
the first start's dialogs, which ended at the middle 16:9 with black beside it (a pane over the whole layout gets side
strips since the part below; that screen was not run again); the cost of reading a pane for each layout draw (the
walks stayed at 60 presents a second); a real 21:9 or 32:9 screen.

**2026-11-25, 16:10: the HUD cut at the scene's width.** The defect the 1920 x 1200 run showed (issue #25): the right
tenth of everything the layouts draw was missing.

- **Measured** with the same temporary log in `draw`, the pass's depth target added
  (`work/runs/w20b/vk_draw_probe3.patch`, `e1.txt`, `e2.txt`; not kept). The game draws the HUD and menus into the
  window texture (3840 x 2160, of which the window shows 2560 x 1440) with a viewport and a scissor of 2560 x 1440, and
  with a depth target of its own bound (depth write on, no test) that has the scene's size: 2304 x 1440 at 16:10. A
  pass covers the area all its targets share (`targets` in `vk_draw.cpp` takes the smallest width and height, as the
  console does), so the pass was 2304 x 1440 and the columns 2304 to 2560 were not drawn: 90%, column 1728 of 1920 on
  the screen. Copy draws the scene into the window with no depth target and was whole. On a picture wider than 16:9
  the scene is wider than 2560 and nothing is cut; in the handheld profile the file is left as read.
- **The fix** (`host/kirby_res.c` `kirby_scn_shape`): a scene narrower than 2560 becomes 2560 wide, its height from
  the picture's shape: 2560 x 1600 at 16:10 (from 2304 x 1440, 23% more pixels), 2560 x 1920 at 4:3, 2560 x 2048 at
  5:4, all under the cap. A picture at 16:9 or wider gets the size it had. The other way, a pass without the depth
  target or one made wider, would be in upstream's renderer or need the place where the game makes that target.
- **Runs** (`work/runs/w20b/`, RX 7900 XTX, S5's walk and a pause): `s1610` at 1920 x 1200 has `kirby: 3D frame
  2560x1600`; the coin counter is whole and the pause menu's blur reaches the right edge, where `r1610` (before) cut
  both (`sm/s1610_vs_r1610.png`, `sm/s1610_corner.png`); against `r1610` 21 of 21 frames, the largest difference 4.7;
  60 presents a second, GPU time 0.9 ms a frame (0.8 before). `s43` at 1920 x 1440 (4:3, not tried before): scene
  2560 x 1920, HUD and pause menu whole, a quarter narrower than at 16:9 as expected, 60 presents a second.

Test: `tests/test_kirby_res.py`, the shape's cases: 16:10 at three outputs, 4:3, 5:4 and 3:2 at least 2560 wide and
1440 high, the wider pictures as before. Before the fix it printed `shape 2304x1440: 2304x1440, expected 2560x1600`;
each of three lines of the fix broken prints a line of that kind.

Not checked: 16:10 or 4:3 with the game's steps on (`HOS_DYNAMIC_RES=1`: whether the depth target follows a lower
level; all six levels are at least 2560 wide only while the steps are off), a first start's movie and bars at 16:10, a
real 16:10 screen, a window (the runs are headless), a slow card with the 23% more pixels.

**2026-11-25, the wipes, the loading screen and the stage panel.** The tester's video at 5120 x 1440 (world map,
stage panel, Start, the stage, pause, Exit Stage): during each change of screen the parts beside the middle 16:9 went
their own way. Beside the stage panel's picture the blurred world map; in the star wipe a band of the loading
screen's olive half as wide as the middle, black beside it, and beside that the old or the new scene, uncovered; the
loading screen itself with black sides.

- **Measured** with the temporary log in `draw`, extended: each draw into a 16:9 colour target with its program, pane,
  textures, blend, stencil, the first 64 floats of its vertex constants, the fragment stage's, and what the program's
  vertex stage reads of each constant buffer (`work/runs/w26/vk_draw_probe4.patch`; not kept). The walk
  (`work/runs/w26/walk.sh`: title, the town's star to the world map, the stage's panel, Start, pause, Exit Stage, Exit,
  with a copy of `work/user`) was found by steering a run with `HOS_INPUT_LIVE` from its shots; logs `s1.txt` (every
  30th frame), `s3.txt` (every 10th over both wipes), `s5.txt` (every program).
  - **The layer narrowed twice.** A wipe draws its layer, the loading screen or the rays, into a target of its own,
    2560 x 1440, with the narrowed layout cameras (`5cfce03bc8b25357` and others, m11 / m00 3.556), so the layer
    covers the middle half of that target. A pane over the whole layout then shows the target in the window texture
    through the star's mask (a 1080 x 1080 texture in the same draw: `f188a9d1...` into a stage, `9da2fa98...` out of
    one), under a narrowed camera again.
  - **The covers.** The loading screen's fill is a pane of 1920 x 1080 at -960, 540 by `5cfce03bc8b25357` with an 8 x 8
    texture and no blend, its colour in the fragment constants; out of a stage the cover is `b96bfac9...`, the same
    pane, a fill with the star's hole cut by the mask. While the loading screen stands, nothing is drawn beside the
    middle: no Copy of the scene, so the sides were black. Its two blots are 900 x 500 panes (`17c677b41ed0780c`,
    `861ed5b8637cdcd9`) moved into the top left and the bottom right corner.
  - **The stage panel.** Its picture is not the scene: panes over the whole layout with 1920 x 1080 pictures the game
    uploaded (`1a89a565...`, `5cfce03bc8b25357`, and `96eec856...` as a 480 x 270 pane scaled by 4), drawn over the
    blurred capture of the world map, which the rule of 2026-11-23 widens. Kirby on the star is drawn over them as
    models.
  - **The stage's name was stretched.** On the loading screen it is a pane of 1920 x 120 (`36da1a91054fc5e9`, text the
    GPU drew into a texture): the shape of a cutscene's bar, so the bars' rule widened it to twice its width, over its
    own shadow. Seen in the shots of the walk before this change.
  - **A layout's program** is told by what its vertex stage reads: its constants up to the pane, 560 bytes or more
    (`Shader::Info::constant_buffer_used_sizes[3]`). Copy, the blurs and the movie's program read none and draw with
    the last layout's still bound; the pause menu's 2398 x 1478 "panes" of the earlier parts by `6f82d471...` and
    `61c3d0c6...` are such draws, the pane the last layout's.
- **The rules** (`gpu/vk/kirby_wide.h` `plan`, the same block of `draw`), for a layout's program under a narrowed
  camera, while this game runs on a picture wider than 16:9:
  - **A layer at 16:9.** A draw into a 16:9 target that is not the window texture (not of the last present's size,
    which `kirby_upscale.h` already notes) is widened by the ratio over 16:9 about its centre. The layer then holds the
    screen as at 16:9, and the pane that shows it puts it in the middle.
  - **Side strips.** A pane that ends in all four corners of the screen (its sides on the layout's sides and its top
    or bottom on the layout's, within 4 units, not turned: the pane over the whole layout) is drawn again for each
    side, before the draw itself: `draw` calls itself with the strip as the scissor and a viewport as wide
    as the device allows (`maxViewportDimensions`, 16384 here), placed so that the pane's outer edge is on the
    picture's edge. The strip then shows the pane's outer slice stretched over it: 100 of the middle's 1280 columns at
    5120 x 1440, 51 of 1905 at 3440 x 1440. A flat fill is the same colour; the star's hole keeps its shape in the
    middle. Strips and middle share no pixel, so blend and the order with the other draws are the game's. Not for a
    mesh, indirect or query draw or with a copy of the target open; a nested draw applies no rule. With a limit under
    twice the viewport a pane over the whole layout is widened instead.
  - **A pane in one corner is moved.** The loading screen's blots end on one side of the layout. A strip showed the
    blot's outer slice down the whole side: a darker band with a seam at the middle's edge, seen on a 32:9 picture
    in a window (the first form of this change did that). The draw's viewport is moved aside instead, by half of
    what the narrowing leaves (1280 x (1 - 16:9 over the ratio) pixels of 2560), its width the game's: the blot is
    in the picture's corner with its own shape, over the fill's strip. No second draw, so the device's limit and the
    kind of draw do not matter. In a wipe's layer the blot would end at the layer's side and the cover's strips would
    smear it, so there its viewport is put off the target: the blots come when the wipe is over.
  - **A bar samples nothing the GPU drew**: the stage's name has its shape again.
- **Rejected.** Widening a cover whole (the star and the stage's picture twice as wide). Clearing the strips with the
  fill's colour (it ignores blend, so a cover that fades would pop, and it needs the colour's place in the
  constants). A strip for every pane that touches a side of the layout: a button that slides in over the edge and the
  pause menu's glow touch it too (`work/runs/w26/edge.py` lists them), and would smear across the strip.
- **Known weakness.** A shape inside the slice is smeared along the strip: the star at its largest and the rays for a
  few frames of a wipe, the edge of the stage panel's picture for as long as the panel is open (buildings and sky as
  horizontal bands), and at the seam the strip shows what is 100 columns further in.
- **Runs** (`work/runs/w26/`, RX 7900 XTX, the shots looked at; `b*` the tree before the change, `f*` with it):

| run | picture | seen |
|---|---|---|
| `b5120` | 5120 x 1440 | as the video. In the 14 shots (one in 30) with the cover over the middle, no column beside it is the cover's olive |
| `f5120` | 5120 x 1440 | the cover and the loading screen from edge to edge (88 to 100% of the sides olive in those shots), the star's hole round in the middle, no band, no scene beside a cover, the blots drawn out to the edges (a seam at the middle's edge; `g5120`, with the blots moved instead: in the picture's corners, the sides flat olive), the stage's name at its own width; beside the stage panel's picture its edge drawn out, no blurred map |
| `f3440` | 3440 x 1440 | the same (76 to 100% of the sides); `g3440` as `g5120` |
| `f4k` against `b4k` | 3840 x 2160 | 167 of 167 frames, 15 over 4, the largest 23.1, each in a change of screen. Two runs of one build (`a4k`, `a4k2`) differ in the same frames: 21 over 4, the largest 23.6 |
| `f1610` against `b1610` | 1920 x 1200 | 165 of 167 frames, 21 over 4, the largest 39.8 at present 4140: the wipe out of the stage is a few presents ahead in `f1610` (`cmp1610.png`); `a1610`, an earlier run with the change, against `b1610`: the largest 23.4 |
| `fS5` against `bS5` | 5120 x 1440, S5's walk and a pause | 33 of 33 frames, the largest 3.6: title, HUD, pause menu and its blur as before |

  Each run ended with no error line. The walks are 85 s with shots at 1280 x 360 (1720 x 720 at 3440 x 1440).

Tests: `tests/test_kirby_wide_keep.py`, the block and the header at 32:9, 21:9, 16:9, 16:10 and 4:3, with the draws
measured: the loading screen's fill, both covers and the stage's picture get two nested draws whose scissors are the
strips to the pixel, the pane's outer edge on the picture's edge, the draw itself with the game's viewport and scissor;
a blot moved whole to the picture's corner with no strip (also with a limit of 4096) and put off the target in a layer;
a layer's draws widened; the stage's name left; and left: a mesh, indirect or query
draw, a copy of the target open, a pane larger than the layout, a button over the edge, a turned pane, a program that
reads no layout constants, a camera not narrowed, the window texture taken for a layer, the other game. Before the fix
it printed `32:9: FAIL: the loading screen's fill: two draws of its own, one a side strip`, `FAIL: a layer's draw (a
ray, 22 x 512): its viewport wider by the ratio over 16:9 about its centre`, `FAIL: the stage's name, a pane of a bar's
shape with text the GPU drew: left` and six more, the same at 21:9 (`work/runs/w26/test_before.txt`). Ten lines of the
fix broken one at a time each print a `FAIL:`.

Not checked: a real 21:9 or 32:9 screen; the wipes of the other worlds, of doors and of a boss (the same rules if they
are made the same way; their layers may use programs and panes not seen here); a device with a viewport limit under
5120 (the widening instead of strips is tested, not seen); the handheld profile; the dialog over the pause menu, whose
blurred capture holds the menu stretched to the picture's width (as before this change); whether a pane in a corner
of some other screen now gets a strip it should not (none in this walk: title, town, world map, stage, pause).

**2026-11-25, 16:10 and 4:3: the HUD and menus at their own shape.** Issue #25's second report, two shots at
1920 x 1200 (v0.6.0 or later: the coin counter is whole): the world round, the HUD and menus too high. The coin
measures 38 x 45 pixels and the pause menu's dotted ring is an oval.

- **Not a regression: the stated behaviour.** `kirby_wide_ui` returned for a picture not wider than 16:9, so the
  layouts filled the 16:9 window texture and the present squeezed it to the picture's width: everything a layout
  draws was 16:9 over the ratio too high, 1.111 at 16:10 and 1.333 at 4:3. The README called it "drawn a little
  narrower". The part above fixed only the cut right tenth.
- **Measured** in the shots of S5's walk with a pause at 1920 x 1200 on the tree before the change (`b1610`): the
  coin's orange ring 38 x 44 pixels (`work/runs/i25/coin.py`: the largest orange blob at the top right), where a
  3840 x 2160 run has 75 x 79 (0.95 wide for 1 high, against 0.86); the ellipse through the dots of the ring round the
  pause menu's Waddle Dee count 1.278 high for 1 wide, 1.152 at 16:9 (`ring.py`; the menu's panes are 2.5D, so the
  ring is no circle at 16:9 either), 1.532 at 1920 x 1440.
- **Chosen.** The layouts keep their 16:9 shape at the picture's whole width, centred: the HUD then sits 5% of the
  height further from the top and the bottom at 16:10, 12.5% at 4:3. The other way, the layouts at the picture's
  whole height with their sides cut, loses the coin counter and the health bar. The HUD at the screen's edges
  (upstream's `hos_wide_ui.c`) is not done for this game on any shape.
- **The cameras** (`host/kirby_wide.c` `kirby_wide_ui`, `nx2/kirby_wide.py` `UI_HOOK`): write q for the ratio over
  16:9 (0.9 at 16:10, 0.75 at 4:3). On a picture narrower than 16:9 a projection still at 16:9 has its second row
  scaled by q, all four lanes, as the first is scaled by 16:9 over the ratio on a wider one. m11 over m00 is then the
  picture's ratio on both, which is what the renderer takes for a narrowed camera (`narrowed`). Only for a picture
  narrower by 1% at least, the renderer's own threshold: a layout lowered where the rules below do not apply would
  leave a cutscene's bar short of the picture's edge. The hook's text changes (the second row is no longer `const`),
  so the game's C is lifted again.
- **The renderer's rules** (`gpu/vk/kirby_wide.h`, the same block of `draw`): every rule of the parts above has its
  twin along y. `axis` gives 0 for a picture wider than 16:9 by 1% and 1 for one narrower by 1%; `Plan` carries it,
  and `draw` applies the factor, the shift and the strips to the viewport's x and width or its y and height.

| draw | wider picture | narrower picture |
|---|---|---|
| the pause background (a whole-layout pane sampling a capture of the picture's shape) | viewport wider by the ratio over 16:9 | viewport higher by 1 / q about its centre |
| a cutscene's bar | widened the same | heightened by 1 / q: its outer edge is back on the picture's, and it takes the share of the height it has at 16:9 |
| a full-screen movie | narrowed, the strips beside it cleared to black | lowered by q about its centre, the strips above and below cleared to black |
| a layout's draw into a layer (a 16:9 target that is not the window texture) | widened back | heightened back by 1 / q |
| a pane in all four corners | a left and a right strip drawn first | a strip above and one below: the scissor is the rows between the viewport's edge and the lowered pane's, the viewport as high as the device allows (`maxViewportDimensions[1]`) with the pane's outer edge on the viewport's; with a limit under twice the viewport, heightened instead |
| a pane in one corner | moved aside by half of what the narrowing leaves; off the target in a layer | moved up or down by the viewport's height x (1 - q) / 2; off the target in a layer |

  `corner_sides` along y gives the bottom and the top (1, 2) of a pane that also ends on the layout's left or right.
  Left on both kinds of picture, as before: Copy, a hint video, a HUD pane, a pane that only touches an edge, a turned
  pane, a program that reads no layout constants, the other game, a 16:9 picture.
- **The viewport's y.** The layout's +y is up, and so is the camera's (m11 positive). `dynamic_state` turns a
  viewport over (a negative height) unless the window origin is the lower left, and this game's is
  (`nvn_origin_lower_left`: it never asks for the upper left). So the layout's top is the higher row of the target,
  and a pane in a top corner moves by a positive number of rows. The strips, the movie's cleared rows and the factors
  are the same either way (a pane over the whole layout is symmetric); only the corner's shift has a sense, and it is
  written for this game's.
- **Runs** (`work/runs/i25/`, RX 7900 XTX, headless, the shots at the picture's own size and looked at; `b*` the tree
  before the change, `f*` with it and the game's C lifted again):

| run | picture | seen |
|---|---|---|
| `f1610` against `b1610`, S5's walk and a pause (`g1610`: again with the tree as committed, the same numbers) | 1920 x 1200 | the coin 38 x 40 (38 x 44 before; 0.95 as at 16:9), 52 rows lower; the ring 1.149 (1.278 before, 1.152 at 16:9); health bar, hint, title and pause menu at their shape, the blur to all four edges; 60 presents a second, GPU time 0.9 ms a frame (0.8 before) |
| `f43` against `b43`, the same | 1920 x 1440 | the coin 38 x 40 (38 x 53 before); the ring 1.150 (1.532 before); the same seen |
| `ff1610` against `bf1610`, a first start | 1920 x 1200 | the opening movie's picture 1920 x 967 with 116 and 117 black rows (before 1920 x 1073 with 63 and 64: the file's own bars, 57 rows of 1080, stretched with it); the beach cutscene's bars 70 rows at the top and the bottom edge, as before; the three dialogs' white pane to the top and bottom |
| `fw1610` against `bw1610`, the walk into a stage and out | 1920 x 1200 | the loading screen and both wipes' covers from the top edge to the bottom, the star and the stage's emblem round, the blots in the top left and the bottom right corner, the stage panel's picture to both edges, the stage's name at its own shape |
| `f4k` against `b4k`, S5's walk and a pause | 3840 x 2160 | 32 of 32 frames, the largest difference 26.3 at present 750, the next 12.6; the ring 325 x 375 in both. At present 750 the star's landing in the town is a few presents later in `b4k`, and so it is in a second pair (`f4k2`, `b4k2`: 29.6). Load timing, not the change: the log's line for presents 600 to 720 has 48.0 and 49.9 a second in the two `b` runs and 54.1 and 54.3 in the two `f` runs, and the verify walk of the tree before the change (`vref_xtx`, below) has 54.7 |
| `v_xtx` against `vref_xtx`, the verify skill's walk | 3840 x 2160 | 21 of 21 frames, the largest difference 1.0 |
| `v_igpu` against `vref_igpu`, the same on the Ryzen's integrated GPU, 240 s | 3840 x 2160 | 11 of 12 frames (the run ended a shot earlier), the largest difference 3.3 |
| `f5120` against `b5120`, the same | 5120 x 1440 | 32 of 32 frames, the largest difference 6.9; the ring 207 x 243 in both |

  Each run's log has the same kinds and counts of error lines as its `b` run.
- **Known weakness**, the strips' as on a wide picture: a shape that reaches the outer slice is smeared along the
  strip. At 16:10 a strip is 5% of the height: the ends of a wipe's rays go straight up and down through it for a
  few frames (`fw1610`, present 4080).

Tests: `tests/test_kirby_wide.py`, the UI hook at 16:10 and 4:3 on both kinds of layout camera (the second row and its
fourth lane by q, the first left), a world camera at 16:10 and a picture under 1% narrower left; before the fix `build 395fc326, UI at ratio 1.6,
m00 0.0010416667: 0.001042 0.2500 0.001852 0.5000, expected 0.001042 0.2500 0.001667 0.4500` and three more of the
kind for each build. `tests/test_kirby_wide_keep.py`, the block and the header at 16:10 and 4:3 with the draws of the
parts above, along y: the background and a bar heightened, the movie lowered with its two strips cleared, a whole
pane's two strips (scissor to the pixel, the viewport within the height limit, the pane's outer edge on the
picture's; heightened with a height limit of 2048, strips at the height limit with a low width limit only), the blots moved up and down
(off the target in a layer), a layer's draws heightened, and the same draws left, with a pane sliding in over the top
edge and a whole pane moved up. Before the fix `16:10: FAIL: the pause background's viewport wider by the ratio over
16:9 about its centre (higher by 16:9 over the ratio on a narrower picture; left at 16:9)` and 21 more, the same at
4:3 (`work/runs/i25/test_keep_before.txt`); 32:9, 21:9 and 16:9 failed only the new check of the header's factor.
Nineteen changes to lines of the fix, one at a time, each print a `FAIL:` (`test_broken.txt` has the first sixteen).
A second agent read the diff cold: the arithmetic of a wider picture is as it was; its two points are taken (the 1%
in the hook, and the test's limit across the axis, which was under the game's own viewport).

Not checked: a real 16:10 or 4:3 screen and a window (the runs are headless); 5:4 and 3:2; dialog boxes, the map and
the later cutscenes and movies (a pane that ends short of the layout's top or bottom is left short of the picture's);
a device whose highest viewport is under twice the viewport's height (the heightening instead of strips is tested,
not seen); the handheld profile; 16:10 with the game's resolution steps on.

**2026-11-26, the 2D effects and a layout's clip.** Issue #20's last comment, four shots at 5120 x 1440 on v0.7.0:
a deleted file's explosion twice as wide as high and over the whole picture, the title's sparkles drawn out to the
right of the Star-Crossed World logo, File 1's "Wild Mode" ribbon out of its card's left and cut after "Wild", and a
thin white line at the bottom left of a stage, marked "?". The first three were seen again here (`work/runs/i20c/`,
RX 7900 XTX, headless; `x1` a run steered by its shots, `b_del_*` the same presses as a script).

- **Measured: the effects' views.** A per-draw log (`probe5.patch`, not kept) with the whole of vertex slot 5 for the
  programs that read no layout constants. The effect programs (`de0087a4d1b98550`, `a0dce6d3515f7912`,
  `99446480367b646d` on the title; `68e1fae15a631d89`, `17403539aec844d2`, `179366456585e790` for the explosion) take
  a block of 592 bytes there: the view at +0, the projection at +64, their product, the three inverses, the eye. The
  world's effects have the world camera's projection (0.603, 2.1445 at 32:9). The title's sparkles have the layouts'
  orthographic 1920 x 1080 (0.00104167, 0.00185185) and the explosion their 2.5D camera (2.53727, 4.51071, the view at
  z -2435.78): both still 16:9, so these draws covered the whole 16:9 window texture and the present stretched them.
- **Who writes it** (gdb watchpoints on the block; an access watchpoint, since the same values are written each
  frame and a write watchpoint reports only a change). The frame's buffer is a copy (`main+0x5ba2a0`, called by a
  script's closure at `main+0x776a38`) of the effect system's block for that view (`[system+0x62d8] + view x 0x250`;
  on the title two, the world's and the 2D one). That block is filled by another closure, `f_807962e4` (`main+0x7762e4`),
  from a block of the script's own: `ldr x1, [x9, #0x10]` at `main+0x776334`, then the projection at `[x1]`, 4 x 4 by
  columns, and the view at `[x1, #0x40]`. The interpreter (`main+0x7cff00`) copies that block in each frame with the
  call's arguments. So the 2D camera's projection reaches the effects by a way of its own, not through `f_8087a75c`
  where `kirby_wide_ui` sits.
- **The change, game side** (`nx2/kirby_wide.py` `FX_SITE`, `FX_HOOK`; a sixth site): C after that load takes the
  first two rows out of the script's block (word k of the first at +16k, of the second at +16k + 4), hands them to
  `kirby_wide_ui` and stores the words it changed. One rule for the layouts and their effects: a projection still at
  16:9 is narrowed by 16:9 over the ratio (lowered by the ratio over 16:9 on a narrower picture), one at the
  picture's ratio is left, so the world's views pass. The hook's text is new: the game's C is lifted again.
  Not done in the renderer (a viewport narrowed for a program that reads such a block): it would read guest memory
  for every such draw, and the inverses in the block would not match what is drawn.
- **Measured: the clips.** The same log, the draws whose scissor is not their viewport (`scis.py`), all by layout
  programs under a narrowed camera into the window texture's 2560 x 1440 viewport:

| draw | pane, in layout units | the game's scissor | seen at 5120 x 1440 before |
|---|---|---|---|
| the ribbon on Select a File (`6c84f81b9f707f46`, and its text `36da1a91054fc5e9`), 2.5D camera | 473 x 48 scaled 1.03, from x -1034 | 139, 721, 645 x 86 | out of the card's left, cut after "Wild" |
| the stage panel on the world map (`207e664b29885e2c`) | 610 x 610 and 150 x 150 about the centre | 880, 307, 800 x 280; 1180, 587, 200 x 320 | a clip too wide: nothing seen |
| the portrait in a dialog's left end (`5cfce03bc8b25357`) | 154 x 168 scaled 0.85 at x -902, 7 units past the layout's left edge | 0, 44, 168 x 184 | no portrait at all (the narrowed pane is columns 635 to 723) |
| a world's name on the map (`36da1a91054fc5e9`, `f4bcf383...`), 2.5D camera | 664 x 148 and 490 x 26 scaled 0.8 at x 677 | 1857, 131, 651 x 150; 1868, 67, 629 x 54 | "Natural Plains" missing, its white line alone |

  A scissor is in pixels for the layout at 16:9 (1.333 a unit), and the pane is drawn narrowed (0.667 a unit at
  32:9) about the viewport's centre: a clip about the centre is only too wide, one off centre is in the wrong place.
  The ribbon's ended at column 784 of 2560, left of the narrowed card's middle.
- **The change, renderer** (`gpu/vk/kirby_wide.h` `clip` and `plan`, two lines of the same block of `draw`): for a
  layout's program under a narrowed camera, the scissor is mapped as the pane is. An edge inside the viewport goes
  about the viewport's centre by what the camera is narrowed by, then by the plan's shift (a pane in one corner
  takes its clip to the picture's corner); a pixel is in when its centre is. An edge on the viewport's own edge
  stays: there the game cuts nothing a 16:9 screen shows, and the layouts are not cut to the middle 16:9, since a
  strip and a moved pane draw beside it. So a scissor over the whole viewport is itself, and the portrait's clip is
  columns 0 to 724 at 32:9. `draw` sets the clip before `dynamic_state` and gives the game's back after it, as it
  does the viewport. Left: a draw that is widened back (a layer's: the two factors' product is 1), any other
  program, camera, target or game. A clip narrowed to no pixel is put off the target, a scissor of 0 x 0 being none.
  The side strips are cut by the clip as drawn: one that reaches the layout's side goes on over that side's strip,
  any other leaves the strips out. `plan`'s early returns became one chain, so that the clip is made once, before
  the strips.
- **The first form, and what a second agent found** reading the diff cold (it had the diff and the tests, not the
  measurements). The first form narrowed both edges wherever the scissor did not span the viewport, and cut the
  strips by the game's scissor. Two defects, both taken: a whole pane with a clip from the layout's side had its
  strip cut at the game's column and its own clip started at the middle's edge, a gap between them (columns 500 to
  640 for a clip of 0 to 500 at 32:9); and an edge on the viewport's edge was narrowed too, so a scissor one pixel
  short of the viewport cut what the whole one did not. The edge rule above removes both, and the test for "spans
  the viewport" with them. Its points on the tests are taken too: a viewport that is not the target's, a viewport of
  0 x 0, exact values at 21:9 and 4:3, a clip that narrows to nothing on every shape, the strips of a clipped whole
  pane, and words that are not 0 in the middle of the effect view's rows. It found nothing in the hook's C, in
  `plan`'s chain against the old returns, in the block of `draw`, or at 16:9 and for the other game.
- **The white line.** Not seen in a stage (the walk's first minute of Downtown Grassland, full-size shots). The
  world's name on the map is the same picture: before the change the name's text was cut away and its white
  underline, which has no clip, stood alone. A banner with a clipped text in a stage (a mission's notice) would
  look as the reporter's shot does; that is a guess until it is seen, and the reply asks.
- **Runs** (`work/runs/i20c/`; `b*` the tree before, `f*` with both changes and the game's C lifted again; shots at
  the picture's own size, looked at):

| run | picture | seen |
|---|---|---|
| `f_title_*` against `b_title_*`, present 300 | 5120 x 1440, 3440 x 1440 | the sparkles and shooting stars on and round the logo, as at 16:9 (`small/title_ref.jpg`); before, drawn out to its right |
| the same | 1920 x 1200 | no difference seen (the largest 2.6) |
| `f_del_5120` against `b_del_5120`: Select a File, Erase File, three dialogs | 5120 x 1440 | the ribbon inside its card with "Wild Mode" whole; the explosion in the middle 16:9, its smoke round; the stars' boxes 1.00, 1.00, 0.98 wide for 1 high (`star.py`, the median of 14 to 22 stars in presents 2130 to 2190) against 2.02, 1.96, 2.05 before |
| `f_del_3440` against `b_del_3440` | 3440 x 1440 | the ribbon inside its card (before, whole but out of its left); the stars 1.00 and 1.02 against 1.36 |
| `f_del_3840`, `b_del_3840` | 3840 x 2160 | the stars 1.00 in both: the measure's value at the game's shape. 166 of 166 frames; over 30 only presents 2130 and 2160, the explosion, whose smoke differs run to run |
| `f2_walk_5120` against `b2_walk_5120`: town, world map, stage panel, a stage, pause, exit | 5120 x 1440 | 92 of 92 frames, one over 30 (41.2 at present 1740, a wipe: two runs of the tree before differ by 41.2 there). New in the shots: the portrait in the dialog, "Natural Plains" on the map, the ring round the town's star and the burst on a Waddle Dee on their objects, the pause menu's light circles in the middle. HUD, "To World Map", the stage panel, the loading screen, both wipes and the pause menu as before |
| `f2_s5_5120` against `b_s5_5120`: S5's walk and a pause | 5120 x 1440 | 32 of 32 frames, the largest 13.0 (present 750, the star's landing and its sparkles) |
| `f_walk_1920`, `f_s5_1920` against `b_*` | 1920 x 1200 | 98 of 98 and 32 of 33 frames, none over 30 (23.6 and 6.7 the largest); the row of triangles under the world's name is whole (before, cut: its clip was not lowered) |
| `f_s5_3840` against `b_s5_3840` | 3840 x 2160 | 32 of 32 frames, the largest 4.0 |
| `f3_del_5120`, `f3_walk_5120`, `f3_walk_1920`: the clip's second form | 5120 x 1440, 1920 x 1200 | as the `f` runs: the ribbon in its card, the portrait whole, "Natural Plains" and its triangles, the stars 1.00; against `b2_walk_5120` 92 of 92 frames, the largest 27.7, against `b_walk_1920` 97 of 98, the largest 20.5 |
| `f_walk_3840`, `f2_walk_3840` against `b3_walk_3840` | 3840 x 2160 | 92 of 93 and 93 of 93 frames, one over 30 in each (39.4 and 39.2 at present 1740, the wipe again); the two `f` runs differ by 25.4 at most |

  Frame rates as before (58 to 60 presents a second in each idle run). Each log has the same 12 lines that name an
  error as its `b` run. A walk run while other work loaded the PC is no reference: the walks' presses are counted in
  frames and the loads are not, so at 21 presents a second (`b_walk_3840`, shot tools running beside it) the same
  present shows another screen. `b2`, `b3` and `f2` were run on the idle PC, the `b` ones with the change taken out
  and the game's C lifted again.

Tests: `tests/test_kirby_wide.py`, the C the install puts at `main+0x776334` run on a stand-in for guest memory: the
orthographic and the 2.5D projection at 32:9, 21:9, 16:10 and 4:3 (the row and its fourth word scaled, two words
stored, nothing else of the block or the view after it changed), the world's view and a 16:9 screen left with nothing
stored; six sites, none with another word there. Before the fix `install: 5 sites, expected 6` and `build 395fc326,
effect view at ratio 3.555556, m00 0.0010416667: 0.001042 0.2500 0.001852 0.5000 0 0, expected 0.000521 0.1250
0.001852 0.5000 0 2` with four more of the kind for each build (`work/runs/i20c/test_wide_before.txt`).
`tests/test_kirby_wide_keep.py`, the block and the header at the five shapes with the measured draws: the ribbon's
clip (709, 721, 323 x 86 at 32:9, inside the card's columns 700 to 1050; columns 431 to 911 at 21:9, rows 721 to 798
at 16:10 and to 785 at 4:3; the same with a viewport of 0 x 0), the clip about the centre, the portrait's from the
viewport's edge (0 to 724), a clip in a viewport that is not the target's, a corner pane's moved with it, each edge
inside the viewport where it was in the layout within a pixel, and the game's scissor back after the draw; of 40
clips one pixel wide none handed on as no scissor, those narrowed to nothing off the target; left: a clip over the
whole viewport along the axis, in a layer, of a program that reads no layout constants, under a camera not narrowed,
of the other game, in a target not 16:9; a whole pane with a clip about the centre gets no strip, one with a clip
from the layout's side that side's strip whole and no gap. Before the fix `32:9: FAIL: the ribbon's clip: narrowed
with its pane about the viewport's centre (lowered on a narrower picture; the game's at 16:9)` and ten more, six at
21:9 and at 16:10, five at 4:3, 16:9 `ok` (`test_keep_before.txt`, the test's first form); the cases added after the
review failed on the first form of the fix (`test_keep_before2.txt`: the two whole panes with a clip on every shape,
the portrait's edge at 32:9 and 21:9; its line about the ribbon's viewport on every shape was a mistake in the
test's own order, put right). 36 changes to lines of the two fixes, one at a time, each print a `FAIL:`
(`mutate.py`, `test_broken.txt`). The first test with gcc and clang, the second with g++ and clang++; the 153 checks
that read `vk_draw.cpp` or name `kirby_wide` pass.

Not checked: a real 21:9 or 32:9 screen and a window; the white line in a stage; a pane in one corner that has a
clip (the rule is tested, no such draw seen); the effects and clips of screens not reached (shops, the map's other
worlds, a boss, co-op, the Controls menu); the handheld profile. Still as before: a pane that reaches past the
layout's side (Online Settings, Erase File, Saving...) ends at its own end beside the middle 16:9, where a 16:9
screen cuts it; the smear beside the stage panel's picture; a dialog over a blurred capture shows the capture
stretched. Also not checked: where a 2D effect lands on a thing far to the side of a wide picture (the two seen are on
things near the middle, and on them).

**2026-11-27, 16:10: a figure's card.** Issue #25's fourth comment, a shot at 1920 x 1200 of a figure's card in the
figure collection (town, Collection, a figure) next to a Switch shot of the same card: "the UI on the figure is wrong,
and also the lighting". Seen again here (`work/runs/fig/`, RX 7900 XTX, headless, the launcher's build of 7b45734 with
the renderer built from the tree, a copy of the player's save; `run.sh <name> <WxH> <s>` and `press.sh` steer a run by
its shots, as w26's did; `fig169.png`, `fig1610.png`, `fix1610.png` the card at 1920 x 1080, at 1920 x 1200 before
and after).

- **The shape is right.** Text pitch, the card's height and the figure over the picture's width are those of the
  Switch shot (0.031, 0.27 and 0.22 of the width in both): the layouts at their 16:9 shape at the whole width, as above.
- **Two dark lines above the card and two below, only at 16:10.** A column through the blurred backdrop: at 16:9 one
  soft shadow over the card's gold edge (values 224 to 187), at 16:10 two shadows stacked and the gold edge darkened
  (110 to 42, the edge 106 to 56); below the card, none at 16:9 and two 18 and 30 rows under it at 16:10. A per-draw
  log of what `plan` changes (`probe.patch`, not kept): six panes the width of the layout and 8 to 16 high, at y 304,
  307, 158, 148, -348 and -358 (2000 x 10, 2000 x 8, 1994 x 16, 1974 x 16; programs `5cfce03bc8b25357` and
  `67b731ab26e10f78`), heightened by 1.1111 as cutscene bars (`bar`: as wide as the layout, centred, no higher than an
  eighth). On a wider picture widening such a pane changes nothing it shows; along y the heightening about the centre
  takes it 17 to 40 units further out and makes it taller. The cutscene's bars, logged on a first start at the same
  size: 1920 x 64 at -960, 32, moved by 509 and -509 (rows 477 to 541 and -477 to -541), both programs.
- **Fixed** (`gpu/vk/kirby_wide.h` `reaches_end`, `plan`): along y a bar is heightened only when its pane, moved by its
  matrix, reaches the layout's top or bottom (536 units or past); any other goes on through `plan` as a pane (these
  six: no corner, no layer, left). A turned pane is no bar there. The wider picture's rule is as it was.
- **Runs**: `x1610`, the card after the fix: the edge rows as at 16:9 (161 to 140 above, 225 then 240 below, against
  175 to 140 and 226 then 241); `firstx` against `first`, a first start: the beach cutscene's bars 70 rows at the top
  and the bottom edge in both, at presents 6600 to 7500.
- **Left as it is (the user's choice): the figure 11% larger at 16:10.** Against the same card the figure is 1.11 times
  the size it has at 16:9 (1200 over 1080): its camera comes from the projection builders the world's do
  (`nx2/kirby_wide.py` SITES), which keep the game's vertical angle and take the picture's ratio, while the card keeps
  the picture's width. It still sits in its card. A camera keeping the 16:9 horizontal view on a narrower picture
  (more above and below) would match it, for the world too; not done.
- **Not this issue: the figure's lighting and the backdrop's banding.** The figure's base is a flat green and its stars
  grey where the Switch shot has a lit base and white-blue stars, and the blurred backdrop of the collection shows
  contour bands; both the same at 16:9. Not investigated.
- The reporter's shot has no arrows and no "Look" or "Display in House" prompt: the runs here show them (arrows, Guarda,
  Esponi in casa, Indietro) at 16:9 and 16:10 alike, so another moment of the card, not the shape.

Tests: `tests/test_kirby_wide_keep.py`, the bars now at their place (moved by 509 and -509; they were at the
identity, across the middle), and the lines and shadows of the card at y 304, 158 and -358: widened on a wider
picture, left at 16:10, 4:3 and 16:9. Before the fix `16:10: FAIL: a line as wide as the layout across the middle:
widened on a wider picture, left on a narrower one (not heightened: it would leave its place) and at 16:9` and five
more, the same six at 4:3, 32:9, 21:9 and 16:9 `ok` (`work/runs/fig/test_before.txt`). Five changes to lines of the
fix, one at a time, each fail the test (the reset left out, the top only, every pane reaching an end, the rule on a
wider picture too, an end at 236). g++ and clang++; the whole suite with `--strict`: 806 passed, 11 skipped (Windows,
the game's modules, a Vulkan 1.3 device).

Not checked: a real 16:10 screen; 4:3 in the game (the test only); other screens with lines of a bar's shape across
the middle (the rule now leaves them at 16:10 as it should, but none other was seen); a bar sliding in from beyond the
edge (still reaches it: past counts).

### 2026-11-23: issue #22, a frame rate above 60 (research, nothing built)

The reporter has a 144 Hz screen. They find frame generation's ghosting too strong and ask for a real frame rate above 60.
Only research was done: the game's loop paces itself, its logic is a fixed 1/60 s step a frame, and no single time
value could be changed in its place.

**The game's own limiter.** At the end of a frame the main loop (`f_806737e0`, main+0x6537e0) waits until a number of
periods of 16 666 666 ns have passed since its start tick (`[x19+0x50]`). That number is its frame count (`[x19+0x64]`)
times the vsyncs a frame (`[x19+0x10]`, `+0x24` or `+0x3c`, chosen by the mode at `+0x60`; 1 here). It waits with
`SleepThread(10 us)` and `GetSystemTick` in a loop (main+0x659d48 to main+0x659dec). The period is written into the code
(`mov`/`movk` of `0xfe502a`, and its negative as `0xff01afd6`) in four copies of that wait in the same function: eight
loads of the period and four of the negative. The host's `HOS_FPS_MAX` or Game frame rate cap only speeds up the vsync
ticker and the window acquire (`host/nn_vi.c`). With `HOS_FPS_MAX=120` the game still presents 60.0 a second and spins in
the wait: `HOS_TICK_LOG=1` counts 55 373 tick reads in 5 s at main+0x659d54 and main+0x659d68, against 966 at 60
(`work/runs/fps1/tick60.txt`, `tick120.txt`). This is why "a cap of 120 still gives 60" (above, the in-game menu).

**Logic is one fixed step a frame.** In an experiment (the lifted C edited by hand, then restored, not kept) the twelve
period loads were set to 8 333 333 ns. With `HOS_FPS_MAX=120` the game then presented a steady 120.0 a second
(`lim120.txt`, `lim120s.txt`), and the per-frame tick readers (main+0x6594e4 and three more) went from 300 to 600 in 5 s.
The game ran at twice its speed. S5's walk on the frame clock (`HOS_INPUT_FRAME_CLOCK=1`), shot every 600 presents,
matched a normal 60 fps walk (`ref60s.txt`) at the same present number, not at the same time. Mean differences were
1.5 to 4.3 of 255 from present 600 to present 6600, and present 3600 was the same scene at 30 s as at 60 s
(`work/runs/fps1/shots120p`, `shots60`). The step is also written into the code: about 50 places build the float 1/60
(`0x3c888889`, as `movk ... 0x3c88, lsl 16`). There are frame counters as well, such as the far-object one at `+0x3f4`
("far objects at 30 and 15 updates a second", above). Upstream's way does not apply here. Its game reads one frame step
from a time object, so upstream sets that one value to the frame's real time (`realtime_step`, `host/oot_high_fps.h`).
This game has no such value, so a faster loop is a faster game.

What a real 120 or 144 would take:
- **Interpolation.** Logic would stay at 60. Each in-between display frame would draw the scene again with camera and object
  transforms blended between two logic frames. That needs the game's draw split from its update in `f_806737e0`, and
  the transforms found. One way is a pass that draws only. The other is to blend the matrices in the uniform buffers that
  the renderer replays. Neither was tried. Both are large, and both need the HUD, the particles and the skinned
  models handled one by one.
- **Half steps.** Every 1/60 constant, frame counter and frame-counted timer would be scaled. That is about 50 constant
  sites, besides the counters, and integer counters cannot take half a step. Not practical.
- **Frame generation** stays the way to fill a 144 Hz screen. Its ghosting in this game was not looked at.

The vsyncs-a-frame count (1 here) does scale the game's step, as the Switch 1 30 fps mode needs: at 2 the game draws
30 frames a second with a step of two 60ths (2026-11-25, "issue #26, a frame rate of 30", below). The step is not
fixed either: in play the loop is in its variable step mode, and a frame of two or three vsyncs gets a step of 2 or 3.
It is never under 1, so the rest of this section stands: a loop faster than 60 is a faster game. Not checked: the
experiment's sound was not heard, `HOS_AUDIO=0`.

### 2026-11-23: issues #23, #11 and #17, music after a boss

The reports: the boss music keeps playing after the boss is beaten (#23, v0.4.1 too); after a mini boss the level
music does not come back until Kirby leaves the room (#11); the music glitches in one scene (#17, a video, the scene
not named). All three are a change of music: one stream ends or fades, the next one starts.

What the game does with its voices (`host/nn_audio.c`, a temporary trace under `HOS_AUDIO_TRACE` of every append,
start, stop and played count read; S5's walk, title to file select and on, audio on and dumped):

- **Every wave buffer it appends has `isEndOfStream` (@0x19) set**: 807 of 807 in a 120 s walk. The title's
  `.bfstm` is six mono DSP-ADPCM voices fed 14336-sample blocks every 0.3 s; only the first block of each voice carries
  an ADPCM context. The menu's music is two buffers on each voice: the whole track, then its loop part looping.
- A stream that ends is faded (voice volume to 0.07) and its voices released, not stopped; no voice was stopped and
  started again without being acquired again (no "start with a count above 0").
- The engine reads `GetVoicePlayedSampleCount` from one place, `0x805a2360` (lr `0x805a2364`), for each voice
  (`x20`, the `VoiceType` at `+0x20`): position = the start of the buffer it is on (`[x20+0xc8]+0x18`) + the count,
  the count taken modulo the loop length when that buffer loops (`+0x30`), stored at `[x20+0xb8]`. That sum is right
  only if the count starts again with each buffer, which is what the console's renderer does after an end-of-stream
  buffer (and at Stop).

Ours counted from the voice's acquisition, so every position after the first buffer was wrong. Measured with a
temporary trace of the stored position, the same walk with the old count and the new
(`work/runs/music23/a10.txt`, `a9.txt`):

- the title's streamed blocks: old 48000, 96240 ... 337200 inside a 14336-sample block; new 4992, 10224, 1120 ...,
  always inside it;
- the menu's loop part (start 384006, end 1113606): old 809526 where the track was at about 425760, off by the first
  buffer's length modulo the loop for as long as it played; new (another track, loop 240002 to 1200002) 338880 =
  240002 + 98878 played since the switch, then wrapping at the loop's end.

The music still sounded the same (the mixer never used the count; RMS by 4 s windows matches before and after,
`work/runs/music23/a2.txt`, `a4.txt`), but the engine's idea of where each stream is was wrong. A music change that
waits for a stream's position (an end, a loop point, a fade to its end) is where that shows. That is the likely
link to the three reports. No scripted run reaches a boss, so this is not proven.

Fix (`host/nn_audio.c`, each line marked `(inhale)`):

- `read_wb` reads `isEndOfStream`; a finished non-looping buffer with it sets the count to 0.
- Stop (as the update applies it) sets the count to 0, as on the console; not seen used by this game, which acquires a
  voice again for each sound.
- `GetVoicePlayedSampleCount` answers the count as of the last update (`played_seen`, set in `commit` with the
  released buffers): the engine reads the count and the released buffers from the same update, and a buffer the mixer
  finished in between would otherwise show a count restarted with the old buffer still current.
- The ADPCM history is not reset at an end-of-stream buffer: the title's blocks after the first carry no context, and
  a reset would click at each.

`tests/test_audio_voice_played_count.py` cuts `read_wb`, `next_source_frame`, `apply`, `commit` and the voice calls and
plays authored buffers: plain buffers count on, an end-of-stream buffer restarts the count at its end, the count is the
last update's, a looping buffer counts on, Stop restarts it, Pause keeps it. Before the fix it printed
`FAIL:96 played() == 5 (69, not 5)`; each of the three changes undone fails it. `tests/run_all.py --strict` with both
header folders: 795 passed, 0 failed, 11 skipped.

Not checked: a boss (#23), a mini boss (#11) and #17's scene, which only a player's run reaches; the Opus streams of the
stages (the walk reaches only the title's `.bfstm` and the menu's music; the Opus voices go through the same call).
Helpers in `work/runs/music23/`: `run.sh <name> <seconds>` (a build of the tree, headless, audio muted and dumped to
`<name>.wav`, the trace on), `sessions.py <log>` (each voice's acquisitions, appends and states), `rms.py <wav>`,
`dis.py <image dir> <hex address> <count>` (capstone on `work/sa/image`), `temp_trace.diff` (the trace).

### 2026-11-24: handheld on a slow GPU (an Iris Xe laptop at 20-28 fps)

The report: an i7-1365U (Iris Xe, Mesa 26.2.6, Fedora 44), nightly-85-bbb6f74, 20-28 fps in the first stages with the
handheld profile already on. Its log shows no fault. A frame there is 52.7 ms: game 13.1, renderer 33.6, GPU fence
5.3, the GPU 47% busy and 17-24 ms a frame. That laptop could not be reached, so the runs are on two others: this PC's
Radeon 610M (Ryzen 9 7900X, RADV; `work/runs/igpu/`) and a ThinkPad T480s (i5-8250U, UHD 620, Mesa 26.3.1, the same
Intel driver as the report's; `work/runs/dohko/`). S5's walk, headless, `HOS_HANDHELD=1`, the pass trace and the frame
trace on, shots every 300 presents.

**The handheld scene does not step down under GPU load.** On the 610M the GPU took 26.9 ms a frame and the scene
stayed at 1920 x 1080 from present 1200 to the end (`b0`, `b1`), with the real clock too (`RX_VK_TS_SCALE=1`, `ts1`)
and with the clock ten times fast (`ts10`). On the UHD 620 it took 77.9 ms a frame, and the scene stayed at 1920 x 1080
(`warm`). The game did step to 1600 x 900 for a few hundred presents at the start of a first run after a build (`b0`
at presents 600-900, `warm` at 300-900, `g1080` at 600-900), not in the runs after (`b1`): what moves it is not found.

**The handheld set.** Right after the six docked levels (0x97ce8) the file holds five sizes as (width, height):
1920 x 1080, 1600 x 900, 1120 x 630, 960 x 540, 640 x 360. With all five given one size the scene holds it for the
whole walk.

**A stepped-down frame was drawn cropped and dark: the stand-in for the game's upscale network.** Whenever the scene is
below the first size by a step of the game's own (`b0`: 1600 x 900) or is under about 1280 x 720 (`l2`, `l3`, `e1`:
1120 x 630 and below, whatever the entries written; `e2` at 1280 x 720 not), the game takes another route from colour
grading to the screen: three passes (`94393ed0fcd780c9`, `c17b5543a23da415`, `c5defd56e2c80848`) at the scene's size,
then a network (compute `2e0288cb2abe176e` or `cf6c798537325d54`) that upscales their result into the window texture,
in place of its Copy (`272f3b6f806b3a33`). The window texture is 3840 x 2160 and the game shows a part of it
(`nvn: window crop 0,0 1920x1080` in handheld, `2560x1440` docked at a 4K output); the network writes that part.
On a card where the network is left out (`not translated: a network left out on this card`: the 610M, the UHD 620)
upstream's `upscale_stub` stands in for it, and its stand-in (`movie_upscale`, "movie upscaling uses the linear compute
path") fills the whole 3840 x 2160. So the screen showed the lower left quarter of the scene, twice as large, under a
HUD in its right place; and dark, since that shader reads the picture decoded and stores it as read. Seen in the
released build with the shipped table and nothing set: `b0` at presents 900 and 1200, `warm` at 900
(`sheet_b0.png`). Found by a frame dump (`RX_VK_DUMP=1800`, `d630`: step 107, the last pass, holds the whole scene), the
copy log (`RX_VK_LOG_COPY=1`: no copy to the window) and the log's `rejected compute` line.

The fix (`gpu/vk/kirby_upscale.h`; one marked block in `upscale_stub`, `vk_draw.cpp`, and one marked line in
`do_present`, `vk_replay.cpp`): each present notes its texture's size and crop; where the stand-in's output image has
the window texture's size, the window shows a part of it and both images have one format, the scene is blitted into
that part alone, for this game only. Both images hold the encoded bytes, which a blit copies as they are. Any other
case goes on to upstream's stand-ins as before (a window that shows its whole texture, the other game).
After it: `f630` (1120 x 630) and `f360` (640 x 360) against `b1`, 0 frames over 30; on the UHD 620 the game's own
step (`g1080` at 600 and 900) is right (`sheet_fix.png`, `sheet_final.png`). The stand-in is also cheaper than the
one it replaces: 1120 x 630 went from 55.8 to 59.9 fps on the 610M.

**`HOS_SCENE_HEIGHT=<lines>`** (`host/kirby_res.c`, `kirby_scn_handheld_patch`, called from `kirby_read_done`). In the
handheld profile it gives all five sizes of the handheld set the 16:9 size of that many lines, held to 360 to 1080
(the set's own smallest and largest), each side even, when the bytes are the ones known. Unset, the file is left as
read, as before. `HOS_DYNAMIC_RES=1` leaves it as read too. Docked is not changed. No default changes: which height
the handheld profile should take by itself is not decided.

**The menu rows over the switches** (`gpu/vk/menu/kirby_env_rows.cpp`, `host/kirby_option.h`). Graphics' Handheld scene
size (`handheld_scene_size=`: 0 the file as read, 1 900, 2 720, 3 540, 4 360 lines; shown with the handheld profile),
Graphics' Dynamic resolution (`kirby_dynamic_res=`; shown docked), Audio's Centre in front speakers
(`centre_to_front=`) and Debug's Graphics queue order (`kirby_queue_order=`) are read by the host where it read the
variable alone: the variable when it is set (`HOS_SCENE_HEIGHT` when it is a number), else the row's line in the
options file through `hos_ini_option`. No `HOS_OPT_*` id: the ids are upstream's file (`gpu/vk/vk_api.h`), and the
host reads each once, as the ScnCommon file loads, the first queue submission or the first 5.1 mix, so each row
applies after a restart. A row whose variable is set is locked and says why. The options file is opened only for
ScnCommon's reads, not every file's.

| run (S5's walk, handheld) | scene | presents a second | GPU time a frame |
|---|---|---|---|
| Radeon 610M, default (`b1`, `g1080`) | 1920 x 1080 | 33.0, 33.2 | 27.2 ms |
| Radeon 610M, `HOS_SCENE_HEIGHT=900` (`h900`) | 1600 x 900 | 43.0 | 20.2 ms |
| Radeon 610M, `HOS_SCENE_HEIGHT=720` (`h720`) | 1280 x 720 | 55.8 | 14.7 ms |
| Radeon 610M, `HOS_SCENE_HEIGHT=540` (`g540`) | 960 x 540 | 59.9 | 11.0 ms |
| Radeon 610M, `HOS_SCENE_HEIGHT=360` (`f360`) | 640 x 360 | 60.0 | 7.4 ms |
| UHD 620, default (`warm`, `g1080`) | 1920 x 1080 | 10.0, 11.1 | 77.9 ms |
| UHD 620, `HOS_SCENE_HEIGHT=900` (`h900`) | 1600 x 900 | 12.4 | 61.5 ms |
| UHD 620, `HOS_SCENE_HEIGHT=720` (`h720`) | 1280 x 720 | 15.1 | 42.5 ms |
| UHD 620, `HOS_SCENE_HEIGHT=540` (`g540`) | 960 x 540 | 22.8 | 31.6 ms |
| UHD 620, `HOS_SCENE_HEIGHT=360` (`g360`) | 640 x 360 | 28.9 | 22.0 ms |

The shots of each run against `b1` on the 610M (`scripts/kirby_shot_compare.py`): every frame there, none over 30, no
flash (`RX_VK_FLASH=1`), and looked at on sheets (`sheet_h.png`, `sheet_fix.png`). On the UHD 620 against its `h720`:
none over 30. Under 720 lines the picture is the game's three passes and a plain stretch, without its network.

**The render thread without mirrors: the picture holds, the frame rate does not rise.** Auto is off on an integrated
GPU ("the buffer pools have no mirrors"). `RX_VK_ASYNC=1` (the render thread) and `threaded_rendering=1` in the options
file (both threads), each against the serial replay with the flash detector on:

| run | presents a second | shots against serial |
|---|---|---|
| Radeon 610M, 1920 x 1080: serial (`b1`), render thread (`a1`), both threads (`t1`) | 33.0, 31.8, 31.2 | 0 over 30, 0 flashes |
| UHD 620, 640 x 360: serial (`q0`), render thread (`q1`), both threads (`q2`) | 25.1, 23.4, 27.8 | 0 over 30, 0 flashes |

The 610M is held by its GPU (the replay is 3.3 ms of a 30 ms frame), so it can show the picture only. The UHD 620 runs
were made at 640 x 360 before the stand-in's fix, so all three drew the cropped picture: they compare the threads with
each other. Both threads gained 11% there in one run each, the render thread alone nothing, on a CPU with 3 cores left
for the game (Auto is off under 4, whatever the mirrors). That is not a measurement to change Auto on, so
`threaded_choice` is as it was. What would settle it is a run on the report's laptop (10 cores, held by its CPU) with
`threaded_rendering=1`.

**Where the CPU time goes on the Intel laptop** (UHD 620, 1280 x 720, `perf record -e cycles:u` over 50 s of play,
`runs/perf.data` there, and `/proc`'s thread times). A frame is 65.1 ms: game 9.7, renderer 31.7, waiting for the GPU
23.5. Of the user-mode cycles the thread that submits and replays has 29% (the renderer 14%, Mesa's Intel driver 10.5%,
no function over 2.2%), the game's six worker threads 53% (the lifted code: `s_807eff00`, `f_80846ba0`, `f_80847c80`)
and its main thread 9%. On the replaying thread kernel time is 4% of the wall clock against 42% in user mode. The CPU
ran at 1.8 GHz on average (`powersave`, 15 W shared with the GPU). Intel's replay settings are not the cost: with them
forced on the 610M (`RX_VK_UB_SNAPSHOT=1 RX_VK_SPLIT_UBFLUSH=0 RX_VK_SPLIT_BEFORE_DRAW=1`, `x0`) the replay took 3.3 ms
against 3.5, and with them off on the UHD 620 (`p0`) 24.2 ms against 23.0. So there is no one thing to lift on the CPU
side: the game's own code and a replay spread thin, on a CPU held to a low clock.

Tests. `tests/test_kirby_res.py` got the handheld set in its fixture and the cases of the height (the five sizes, the
floor at 360 and the ceiling at 1080, even sides, the docked table untouched, an unknown set left, docked not taking
the variable, the game's steps over it): before the change it does not link (`undefined reference to
kirby_scn_handheld_patch`), and each of six lines of the change undone fails an assertion of its own.
`tests/test_kirby_upscale.py` cuts the stand-in's block out of `upscale_stub` and compiles it with stand-ins for
Vulkan: the blit's source and destination, the corner, and every case left to upstream's stand-ins; each of seven
lines undone fails it (the whole image as before: `got.dstOffsets[1].x == 1920` fails).
`tests/test_upscale_fallback.py`, upstream's check that compiles `upscale_stub` whole, got stand-ins for the block's two
calls, with the other game running. `tests/run_all.py --strict` with both header folders: 798 passed, 0 failed, 11
skipped. `scripts/rename_full.py` 0 places, `scripts/check_third_party.py` 17 parts.

The docked walk on both GPUs of this PC, against a walk of the tree before made the same hour (`r_xtx`, `r_igpu`
against `v_xtx`, `v_igpu`): 21 of 21 and 9 of 9 frames, none over 30. The older references (`work/runs/fence2/`) no
longer fit: the save they started from has changed, and the walk now enters another stage.

Not checked: the report's laptop (the height, the stand-in, the threads); a card that runs the network (NVIDIA: the
route's picture there was never looked at); docked with `HOS_DYNAMIC_RES=1` (the window shows 2560 x 1440 of its
texture there, so the same block applies; no run made the game step there); Windows; the Profile row set in the menu
(the runs set `HOS_HANDHELD`); a 16:10 or wider picture in handheld (the scene stays 16:9 there, as before). A build
made on this PC does not start on the T480s as built: the renderer links this distribution's static libstdc++, which
is compiled for x86-64-v4 (`Illegal instruction` in `_Prime_rehash_policy::_M_need_rehash`); the runs there used
`RX_MARCH=x86-64-v3` and the C++ library linked dynamically.

### 2026-11-25: the footer's render lines ("Resolution: not in gameplay" at all times)

The FPS counter's Dev footer shows the last record published to `gpu/vk/upscale_route.h`, and "Resolution: not in
gameplay" when none came in the last half second. Every path that publishes one is upstream's and knows the other game
only: its two network keys (`gameplay_network`), or an upscale that reads a picture of the scene's format and of the
size `note_scene` saw. The engines never run here (the Upscaler row is hidden). So the footer never had a record in
this game.

**What draws this game's picture.** The scene (B10G11R11, at the dynamic resolution's size) goes into the window
texture (RGBA8) by one draw of Copy (`272f3b6f806b3a33`). Under 720 lines the game's network draws it there instead
(program `454c9063aaa52d56`: one sampled texture, one image, cooperative matrices; it reads an RGBA8 picture, so
upstream's rule, the same format in and out, refuses it), or the blit that stands in for it (`kirby_upscale.h`).

**The change.** `gpu/vk/kirby_route.h` fills the record for the three, and `vk_draw.cpp` publishes it in three places,
each behind `upscale_route::wanted()`: in `draw()` before the wide picture's plan (Copy into a target of the last
present's texture size that is not of the scene's format, sampling first a picture of the scene's format: route
`Stretch`), in this game's block of `upscale_stub` (route `Blit`), and in `route_network_drawn` before upstream's rule
(route `Network`, only into an image of the window texture's size). The picture's size is the part of the window texture
that is shown (`kirby_upscale::shown_part`), else the whole texture. `upscale_route.h` and its words are as upstream
has them.

| case | line 1 | line 2 |
|---|---|---|
| scene at the picture's size | `Resolution 2560x1440 (100%)` | `Upscaling: off, no AA` |
| stepped down, Copy | `Resolution 1600x900 to 1920x1080 (83%)` | `Upscaling: off (stretched)` |
| the game's network | `Resolution 960x540 to 1920x1080 (50%)` | `Upscaling: Built-in` |
| the network left out | `Resolution 960x540 to 1920x1080 (50%)` | `Upscaling: linear blit, no AA` |

**A scene larger than what the window shows.** Docked, the game's window crop is `0,0 2560x1440` at every output
(`nvn: window crop` in the log), of a 3840 x 2160 window texture. At an output above 2560 x 1440, and on an ultrawide
picture, the scene is drawn at the output's size (`host/kirby_res.c`): Copy's viewport is still 2560 x 1440, so the
draw makes the scene smaller (3840 x 2160, or 5120 x 1440, into 2560 x 1440), and the present stretches that part to
the output. Such a scene is recorded at its own size, as not scaled (`Resolution 3840x2160 (100%)`): against the part
it would read 150%, and 200% at 5120 x 1440, where only the width differs. The output's size is not known in the
renderer's record, so a scene stepped down from such a size (`HOS_DYNAMIC_RES=1` at 3840 x 2160: 3360 x 1890) reads
100% too. Not looked into here: what the 2560 x 1440 part in between costs the picture at a 3840 x 2160 output.

**Runs** (RX 7900 XTX, headless, 75 s: title, town, world map, the first stage; `work/runs/fr/`). A headless run draws
no overlay and never asks for a record, so the footer itself was not seen: each run had `wanted()` forced on and logged
every record with the footer's own words (`footer_lines`), both taken out again.

| run | records |
|---|---|
| docked, 2560 x 1440 (`fdock`) | 4035 `Resolution 2560x1440 (100%)`, `Upscaling: off, no AA` |
| docked, 3840 x 2160 (`f4k`) | 4023 `Resolution 3840x2160 (100%)`, `Upscaling: off, no AA` |
| docked, 5120 x 1440 (`fuw`) | 4034 `Resolution 5120x1440 (100%)`, `Upscaling: off, no AA` |
| handheld (`hand`) | 4045 `Resolution 1920x1080 (100%)`, `Upscaling: off, no AA` |
| handheld, 900 lines (`h900`) | 4034 `Resolution 1600x900 to 1920x1080 (83%)`, `Upscaling: off (stretched)` |
| handheld, 540 lines (`f540`) | 4030 `Resolution 960x540 to 1920x1080 (50%)`, `Upscaling: Built-in` |
| the same, `RX_VK_FORCE_UPSCALE_STUB=2` (`fstub`) | 4030 the same sizes, `Upscaling: linear blit, no AA` |

Three or four records at the start of a run are of another Copy (a 3840 x 2160 or 1920 x 1080 picture, before the
title). One kind of record a frame otherwise, so the footer does not change between two.

Test: `tests/test_kirby_route.py` compiles the header with the footer's words for each case and each refusal, and
checks that the three calls stand. `tests/test_kirby_upscale.py` runs the blit's call in its cut (no record while
nobody asks; the scene's size into the part). `tests/test_upscale_fallback.py` got stand-ins for the call.
`tests/run_all.py --strict` with both header folders: 799 passed, 0 failed, 11 skipped (the tree before: 797 passed, 1
failed, `test_sampler_admission`'s concurrent case, which passed in the run after). `scripts/rename_full.py` 0 places,
`scripts/check_third_party.py` 17 parts.

Not checked: the footer on a screen (a windowed run with the counter on Dev); a docked scene stepped down by the game
(`HOS_DYNAMIC_RES=1` at 2560 x 1440 never stepped on this GPU: the header's case only); a card that leaves the network
out by itself; Windows; NVIDIA. Known and left: the title screen, the town and the world map show a resolution too
(4030 records in 4500 presents), since the scene is drawn there, and so will a movie's Copy.

### 2026-11-25: the scene at 5120 x 2880

With a 5120 x 2880 output the scene stayed at 2560 x 1440: `kirby_scn_patch` scaled the six sizes only for a 16:9
output up to 3840 wide, the largest of the game's own size table (`main+0x9aaa70`). The limit is now 5120 wide, the
largest 16:9 output `hos_output_parse` takes. The game makes its scene targets at 5120 x 2880 and draws there; the
window texture stays 3840 x 2160 and the window shows 2560 x 1440 of it, as at every docked output ("the footer's
render lines"), so Copy halves the scene into that part: each pixel of the part is four of the scene's, which is the
only smoothing of edges this game has here (no anti-aliasing runs: section 9, "what a DLAA-class anti-aliasing would
have to work with"). The present then stretches the part to the output.

| run (RX 7900 XTX, headless, 75 s to the first stage; `work/runs/fr/`) | scene | presents a second | GPU time a frame |
|---|---|---|---|
| 3840 x 2160 (`f4k`) | 3840 x 2160 | 59.8 | 4.5 ms |
| 5120 x 2880 (`c5k`) | 5120 x 2880 | 59.8 | 6.3 ms |
| 5120 x 2880, `HOS_DYNAMIC_RES=1` (`c5kdyn`) | 5120 x 2880 (the pass of `5be22000a0782116`), no step seen | 59.8 | 6.3 ms |

The shot in the first stage (`c5k/vk_004200.png`) shows the stage whole, the HUD in its place. Test:
`tests/test_kirby_res.py` (5120 x 2880 scaled by two; 7680 x 4320 left). Not checked: a 5120 x 2880 screen or window
(the runs are headless), a slower GPU, VRAM use, Windows, NVIDIA, a whole stage or a boss. The limit of a picture of
another shape (3840 x 2160's pixels, `kirby_scn_shape`) is as it was.

A 7680 x 4320 scene does not work: tried with a switch made for the run (the scene's size given by hand, a 3840 x 2160
output; `c8k`). The game makes the targets and the scene's passes run at 7680 x 4320 (9.2 ms of GPU time a frame, 41
to 59 presents a second, VRAM 3.0 GB), but the picture in the first stage is black under the HUD
(`c8k/vk_003900.png`). Why was not looked into. An output above 5120 x 2880's pixels is refused before that
(`hos_output_parse`). Three for one is also not what Copy's linear filter averages: it reads four of each nine pixels.

### 2026-11-25: the scene of a picture of another shape, up to 5120 x 2880's pixels

A picture of another shape kept the limit the 16:9 one had before: `kirby_scn_shape` scaled its scene down to 3840 x
2160's pixels, so a 21:9 screen at the 4K output (picture 5120 x 2144) drew a 4450 x 1862 scene and a 32:9 one
(picture 6256 x 1760) a 5428 x 1526 one. The limit is now 5120 x 2880's pixels, as at 16:9 ("the scene at 5120 x
2880"). The picture has at most 5120 x 2160's pixels (`hos_wide_max_px`), so each picture now gets its scene at its
own size unless `HOS_WIDE_MAX_PX` asks for a larger one. A picture of 3840 x 2160's pixels or fewer (3440 x 1440,
5120 x 1440) is as it was. The render targets' pool follows the picture, not the scene: unchanged.

| run (RX 7900 XTX, headless, 3840 x 2160 output, 75 s to the first stage; `work/runs/fr/`) | scene | presents a second | GPU time a frame |
|---|---|---|---|
| `HOS_ASPECT=2.3889`, before (`w21b`) | 4450 x 1862 | 60.0 | 4.7 ms |
| `HOS_ASPECT=2.3889` (`w21a`, `w21a2`) | 5120 x 2144 | 60.0 | 5.4 ms |
| `HOS_ASPECT=3.5556`, before (`w32b`) | 5428 x 1526 | 60.0 | 4.9 ms |
| `HOS_ASPECT=3.5556` (`w32a`) | 6256 x 1760 | 60.0 | 5.8 ms |

The scene's size is the log's `kirby: 3D frame` line and the pass of `5be22000a0782116`. The shots in the first stage
(`w21a2/vk_004200.png`, `w32a/vk_004200.png`) show the stage whole and the HUD in its place: a scene wider than 5120
draws. Test: `tests/test_kirby_res.py` (5120 x 2160 and 6256 x 1760 kept, 7680 x 2160 scaled to 7240 x 2036). Not
checked: a screen or window of these shapes (the runs are headless, the shape from `HOS_ASPECT`), a 5120 x 2160
output of its own shape, a picture over the limit (`HOS_WIDE_MAX_PX`), a slower GPU, VRAM use, Windows, NVIDIA, a
whole stage or a boss.

### 2026-11-25: issue #27, mouthful forms drawn wrong: the geometry stage

Issue #27 shows Scissor-Lift Mouth and Ring Mouth with a tiny, misplaced face, a pale flat body and the ring's inside
a flat disc. The cause was found from the game's data and the renderer's code; both forms were then played to by hand
and are drawn right ("Checked").

**The cause.** A program may have a geometry stage (NVN stage 2) between its vertex and fragment stages. The lowering
had no such stage: each of these codes stopped at its first instruction ("unsupported native opcode", op `0x34e`), the
stage was then not among the program's stages, and the program was keyed, translated and drawn by its vertex and
fragment stages alone. (`program_pick`'s "dropped stages" line was never printed for them: it needs a stage that lowers.)
Upstream has no geometry stage either (looked at `v3.2.0`).

**Where the game has it.** 819 programs, 77 distinct, with 22 geometry stages of 15 codes (112 to 216 instructions):

| file (`gfx/`) | programs with the stage |
|---|---|
| `Actor/Chara/Kirby/DeformKirby/Ring`, `RingClock`, `RingGear`, `Elevator` (the scissor lift) | 26 each |
| `Actor/Chara/Kirby/DeformKirby/Glider`, `DumpCar` | 13 each |
| `Step/Decor/Map/Dlc*/**/MeteorArea` (52 files), `Step/Decor/Motif/Meteor/HoudiniLand` | 13 each |

No other form's model has it (Car, Cone, Vending Machine, Stairs and the rest), which fits "some of the
transformations". The decorations are all the add-on's meteor areas.

**What the stage does.** Its header is Maxwell's (triangle strip out, 3 vertices, one invocation). Every code reads
its three input vertices, copies the position and the generics and emits the triangle. Besides that:

- **The six forms' (15 stages):** from generic 4 of the three vertices (three components) it makes the cross product
  of two edges, times 10000, as integers, and adds it with atomic adds (`RED`, nine a triangle) to three places of a
  storage buffer: 12 bytes a place, the place from generic 0's x of each vertex read as an integer. The buffer's
  address is the geometry stage's first in c0 (`0x410`). By the look of it: each vertex's normal, summed from its
  triangles, for a model whose shape is made in the vertex stage. No triangle is left out.
- **The meteor decorations' (7 stages):** it compares generic 27's x of each vertex with 1.0 and ends without output
  for a triangle the test marks. No buffer.

So without the stage the forms were drawn with every triangle and the same outputs, and with the buffer empty. With
the stage the face, the shading and the ring's inside are right ("Checked"), so the buffer is what they are made from;
who reads it (a later pass of the same model, most likely) was not looked at.

**The codes' own instructions** (`frontend/ampere/geometry_inhale.h`; Mesa NAK's table has OUT, the other names are
this reading's):

| op | read as | lowered to |
|---|---|---|
| `0x34e` | LEPC Rd: the instruction's own address | MOV of 0 (its only use is the next row) |
| `0x357` | BMOV.64: the address of an at-exit handler, which an EXIT then goes through | nothing, and only where the handler is `OUT` (neither emit nor cut), `0x957`, `EXIT`: it ends the output stream, which SPIR-V does by itself |
| `0x957` | the at-exit register cleared (in the handler) | not lowered: the lowering stops at the main code's EXIT |
| `0x923` | ISBERD Rd, [Ra] in the map region: an input vertex's handle from its number | Maxwell's ISBERD (the handle is the number; ALD's vertex operand is then `gl_in`'s index) |
| `0x324` | OUT Rd, Ra, RZ, bits 78-79 emit / cut | Maxwell's OUT with stream 0 |

The renderer's capture ends a code at its first unconditional EXIT; a geometry stage's is handed over whole
(`parse_code`), so that the lowering can look at the handler.

**The renderer** (`gpu/vk/geometry_stage_inhale.h`, called from `vk_shader.cpp`): the geometry code is in the program's
key (`geometry_key`; a program without one keeps its key, so kept programs stand), in its record (`codes[2]`: the
pipeline state list's third code, a mesh program's task stage there) and in the translation, after the vertex stage
and before the fragment stage. The depth conversion and the noperspective outputs' scaling move from the vertex stage
to it. The input is taken as triangles (the header does not say, and the draw's primitive is not known where the
program is translated): a draw of such a program with another primitive is left out with a log line
(`build_graphics`). Eden's EmitVertex and EndPrimitive asked for the GeometryStreams capability, a transform feedback
feature the device is not made with; stream 0 now uses the plain instructions. A device without `geometryShader`
draws as before.

**Checked.**

- The shader preparation from a fresh folder (`RX_VK_PRECOMPILE=1`, RX 7900 XTX, RADV; `work/runs/i27/prep_*.txt`):
  before, "232 failed"; after, "1 failed" and 231 more programs made (85094 against 84863). The 231 are the 77
  programs, each for three vertex input variants. The one left is a fragment stage (`c82e2ab956412ffb`, "no
  unconditional EXIT"), which failed before too and is not a geometry program's.
- The 231 geometry modules pass `spirv-val` (Vulkan 1.3, with the uniform buffer standard layout Eden's modules use).
  One of a form's read through: triangles in, a strip of 3 out, nine atomic adds to `ssbo0`, three EmitVertex and an
  EndPrimitive.
- An unattended walk to the start of Scale the Cement Summit (`work/runs/i27/stage.sh`) with the build before and
  after: the same picture, nothing left out or failed in the log. No geometry program is drawn there.
- **In the game**, played by hand in a window (RX 7900 XTX, RADV, a copy of the launcher's save, 5120 x 2880):
  Scissor-Lift Mouth at the spot of the issue's first picture (Scale the Cement Summit) and Ring Mouth at the spot of
  its second (Concrete Isles). Both are drawn as the game has them: the face at its size and place, the body pink and
  shaded, the lift orange, the ring's inside the mouth with its depth, where the issue's pictures have a red dot for
  a face, a pale flat body and a flat dark disc. The logs name 8 of Elevator's and 6 of Ring's geometry programs
  among those translated in play (matched by their vertex and fragment code keys), nothing failed (551 and 338
  programs, 0 failed) and no draw was left out for its primitive. Two steered headless runs had not reached either
  form before that (enemies, a mid-boss; the save has no Treasure Road of a mouthful form).
- Tests: `tests/test_lower_geometry_inhale.py` (made-up code words: the four instructions, the refused cases, the
  capture) and `tests/test_geometry_stage_key_inhale.py` (`graphics_key` and `program_pick` cut from the source).
  Each fails on the source before the change for the bug's reason.

**Not checked.**

- Who reads the buffer, and so why its sums change the face and the shading. RingClock, RingGear, Glider and DumpCar
  in the game. A draw with another primitive than triangles (none came up: the log has no such line).
- A shot of the build before the change on this PC, at the same spots: the pictures before are the issue's.
- The add-on's meteor areas, NVIDIA, Intel, Windows, a device without `geometryShader`.
- The caches: `vk_shader.cpp` and Eden's files are in the translator's stamp, so the first start after this change
  prepares every program again, as after any change there.

### 2026-11-25: issue #26, a frame rate of 30

The report (an Iris Xe laptop): the game is fine in small areas and lags in large ones; it asks for frame rate targets
(30, 40, 60). Built: a Graphics row, **Frame rate**, 60 or 30, that applies in play. At 30 the game draws 30 frames a
second and each one advances two 60ths of a second, so the game keeps its speed. And a second row, **Keep speed under
20 FPS**, off unless chosen: it raises the ceiling of the game's step from three vsyncs to six, so the game keeps its
speed down to 10 frames a second where its own ceiling puts it in slow motion under 20.

**The engine's frame rate controller.** The main loop (`f_806737e0`, main+0x6537e0; issue #22's section, above) paces
itself with an object that its constructor (`f_80669180`) fills. It is the loop's `this`, and the pointer at
main+0x2c39c68 points to a pointer to it.

| field | meaning | constructor | in play |
|---|---|---|---|
| `+0x60` | mode: 0 fixed step with frame skip, 1 fixed step, 2 variable step | 0 | 2 |
| `+0x10`, `+0x14`, `+0x20` | mode 0: vsyncs a frame, updates a frame, most frames skipped in a row | 1, 1, 10 | 1, 1, 10 |
| `+0x24`, `+0x28` | mode 1: vsyncs a frame, updates a frame | 1, 1 | 1, 1 |
| `+0x34` | mode 2: the step's ceiling (float) | 60.0 | 3.0 |
| `+0x3c` | mode 2: vsyncs a frame | 1 | 1 |
| `+0x40`, `+0x44` | mode 2: the step averaged, over this many frames | 0, 4 | 1, 4 |
| `+0x6c` | mode 2: this frame's step in 60ths (float): the vsyncs of the 60 Hz clock since the last frame began | | 1.0 |
| `+0x71` | this frame is drawn (0: a frame mode 0 skips) | 1 | 1 |

- The update loop (main+0x659834) runs `+0x14` or `+0x28` times a frame in modes 0 and 1, and once in mode 2. About 30
  functions read "the frame's step" by the mode: `(float)+0x14`, `(float)+0x28` or `+0x6c` (`f_8090dd40`,
  `f_806db494`); the 1/60 at main+0x6595b8 is multiplied by it.
- Play, the title screen, the town and the beach cutscene run in mode 2. The first start's dialogs and its opening
  movie run in mode 0 (about 95 s), and so do loads between screens.
- The game writes `+0x3c` = 1 again when it comes back to mode 2 (seen twice in a start). The code that goes to mode 2
  and sets the ceiling of 3.0 was not found by reading.
- The vsyncs are counted by the clock (`GetSystemTick`), not by the host's vsync events: a frame that takes 33 ms has
  a step of 2 whoever made it slow.

**The game already keeps its speed down to 20 frames a second, and not under.** Measured on the RX 7900 XTX, headless,
S5's walk on the wall clock, the log of `HOS_FPS_LOG=1` (presents a second, and the game's speed: the steps a second
over 60), with frames slowed by `HOS_FRAME_SLEEP_MS` (`work/runs/i26/`):

| run | presents a second | step | game speed |
|---|---|---|---|
| 60, nothing slowed (`f60`) | 60.0 | 1.000 | 1.000 |
| 20 ms slept a frame (`sleep20`) | 42.6 | 1.25 to 1.5 | 1.000 |
| 45 ms (`slow45`) | 20.7 | 3.000 | 1.000 |
| 70 ms (`slow70`) | 13 | 1.000 as sampled | 0.42 to 0.50 |
| the host's cap, `HOS_FPS_MAX=30` (`cap30`) | 30.0 | 2.000, 1.750 | 1.000 |
| **`+0x3c` = 2** (`f30`, `r30`) | 30.0 | 2.000 | 1.000 to 1.001 |
| `+0x3c` = 2 and 40 ms slept (`slow40at30`) | 23.0 | 2.750 | 1.000 |

A frame longer than the ceiling's three vsyncs does not get a step of 3: the step falls back, and the game runs in
slow motion (at 13 presents a second, about half speed; the shots of `slow70` are another scene than the 60 walk's at
the same time). So the report's "lag" in large areas is most likely the game under 20 frames a second. The 30 row does
not cure that. What would is a higher ceiling: with `+0x34` held at 6.0 and 70 ms slept a frame the game ran at 13.6
presents a second, a step of 4.25 to 4.5 and a speed of 1.000, and with 8.0 and 100 ms at 9.6 presents and 1.000
(`c70`, `c100`: temporary code then; `c70`'s shots are the 60 walk's scenes at equal wall time). That is the second
row, Keep speed under 20 FPS. It is off unless a player turns it on: on, a frame under 20 frames a second advances
the game by four to six 60ths at once, steps the game's makers did not allow, and those were tried here against one
ledge and one enemy and no more (Not checked, below).

The host's cap of 30 keeps the speed too (the row's shots and `cap30`'s are both the 60 walk's scenes at equal wall
time). This document said "a cap of 30 gives 30 presents with the same game state each, so half speed" (the in-game
menu, above): that is not what this build does. How it was measured then is not recorded; a walk on the frame clock
(`HOS_INPUT_FRAME_CLOCK=1` counts presents) would look like it. The host's cap is still not the row's way: it holds the
game back from outside, so the step is what the clock happens to measure (1.75 in one sample), where the engine's own
30 gives 2.000 every frame.

**The change.** `host/kirby_fps.c`, called once a presented frame (`hos_vi_native_presented`, `host/nn_vi.c`, one
`(inhale)` line):

- `kirby_fps_apply(want30)`: for this game's build only, with the controller made, in mode 2. At 30 it writes
  `+0x3c` = 2 where it finds the game's 1 and a ceiling of 2.0 or more, each present (the game writes its 1 back). At
  60 after that it writes the 1 back where its own 2 still stands. At 60 from the start it writes nothing and reads
  nothing. Another count, or a ceiling under 2 (the step could not reach 2: half speed), is left and logged once.
  Modes 0 and 1 are left: the opening movie and the loads stay at 60 with the row at 30.
- The choice: `HOS_KIRBY_FPS=30` or `60`, else the row, asked every present (`HOS_OPT_KIRBY_FPS`, 1002: the existing
  option callback, `gpu/vk/vk_replay.cpp`).
- `kirby_fps_keep_speed(want)`, before it in the same call: the same build, controller and mode. On, it writes
  `+0x34` = 6.0 (`KIRBY_FPS_TOP`) where it finds the game's 3.0, each present. Off after that, it writes the 3.0 back
  where its own 6.0 still stands. Off from the start it reads nothing and writes nothing. Any other ceiling (the
  constructor's 60.0, a 6.0 that was there before the row went on) is left and logged once. The 6.0 stays through a
  load (mode 0 does not read it). Why 6.0: 4.0 would stop at 15 frames a second, above the 14.5 the UHD 620 makes at
  1280 x 720 (below); 8.0 kept the speed at 9.6 too, a larger step for a frame rate nobody plays at.
- Its choice: `HOS_KIRBY_KEEP_SPEED=1` or `0`, else the row (`HOS_OPT_KIRBY_KEEP_SPEED`, 1003), asked every present.
  The two rows do not need each other: the 30 only needs a ceiling of 2.0 or more.
- The row: `gpu/vk/menu/kirby_env_rows.cpp`, key `kirby_frame_rate`, after Dynamic resolution; hidden while the other
  game runs (`kirby_row`); locked by the variable at 30 or 60. The FPS counter's target follows (`fps_cap_now`,
  `gpu/vk/vk_menu.cpp`): 33.3 ms at 30. The host's own pacing stays at 60: the game's limiter does the 33.3 ms wait.
  Keep speed under 20 FPS is the next row, key `kirby_keep_speed`, a toggle, off in a new options file, hidden and
  locked the same way (the variable at 0 or 1).
- 40 and other targets are not offered: the engine counts whole vsyncs of a 60 Hz clock, so 30 and 20 come free and
  40 does not.

**Checked** (RX 7900 XTX, headless, `work/runs/i26/`):

- S5's walk at 30 with a shot every 15 presents (`f30fine`) against the walk at 60 (`f60`, every 300) by wall time
  (`wallcmp.py`: the logs' present counts give each shot its time): each of the 60 walk's 19 shots has a shot of the 30
  walk within 6.5 of 255 near its time (15 of them within 0.2 s, the rest in a still scene). A shot every 150 presents
  alone (`f30`, the same present twice over) leaves two of 19 over 30, both in a change of screen. 150 of 150 present
  intervals in 30 to 40 ms; 0 flashes in 2882 presents (`RX_VK_FLASH=1`, `fl30`; 0 in 5980 at 60, `fl60`). The walk at
  60 against a walk of the tree with the log alone: 0 of 19 over 30 (`f60`, `ref60`).
- An Everbay Coast stage with an enemy (`st60`, `st30`): the same scene at equal wall time, Kirby, the enemy and a
  jump's frame at the same place (0.1 to 18 of 255, lag 0.3 s; `st_sheet.jpg`).
- The first start with sound (`mv60`, `mv30`, `mv30b`): the dialogs and the opening movie at 60 in both (mode 0), the
  sound of the two runs in step (correlation of the loudness 0.88 to 0.99, lag 0.00 to 0.03 s); the beach cutscene at
  30, its shots the 60 run's at equal wall time (0.5 to 9.4) and its sound in step at a constant 0.23 s (0.96 to
  1.00): no drift.
- The row changed in play by `RX_VK_MENU_SCRIPT` with `RX_VK_SHOT_MENU=1` (`sw2`): 60, 30 for 25 s, 60 again; 30.0 and
  60.0 presents a second, the game's speed 0.997 to 1.004 over the windows that hold a change; the counter shows 30
  FPS and 33.3 ms in green. The row's line in the options file alone (`kirby_frame_rate=1`, `r30`): 30.0.
- `tests/test_kirby_fps.py`: `kirby_fps_apply`, `kirby_fps_keep_speed`, the two choices and the present's call cut
  from the source over a stand-in for the guest's memory, and `fps_cap_now` and the rows' `locked_by` cut and
  compiled. 69 single changes that undo a line of the change each fail it.
- At 60 nothing moved: the verify walk at 3840 x 2160 on the tree without the change and with it, on the RX 7900 XTX
  (21 of 21 shots, 0 over 30) and the Ryzen's integrated GPU (12 of 12, 0 over 30) (`v_ref_*`, `v_new_*`).

**Checked, Keep speed under 20 FPS** (the same PC, frames slowed by `HOS_FRAME_SLEEP_MS`; `work/runs/i26/k_*`; each
run's first 300 presents, which hold the start, left out):

| run | presents a second | step | ceiling | game speed |
|---|---|---|---|---|
| off, nothing slowed (`k_off`) | 60.0 | 1.000 | 3.00 in every line | 1.000 |
| off, 70 ms slept a frame (`slow70`, before) | 13 | 1.000 as sampled | 3.00 | 0.42 to 0.50 |
| **on**, 70 ms (`k_on70`) | 13.5 to 13.7 | 4.25 to 4.5 | 6.00 | 1.000 |
| on, 100 ms (`k_on100`): under 10, the row's limit | 9.5 to 9.6 | 1.000 | 6.00 | 0.56 to 0.58 |
| Frame rate 30 alone, 70 ms (`k_30_70`) | 13.4 to 14.0 | 1.000 | 3.00 | 0.43 to 0.51 |
| both rows on, 70 ms (`k_both70`) | 13.5 to 13.7 | 4.25 to 4.5 | 6.00 | 1.000 |
| both rows on, 45 ms (`k_both45`) | 20.7 to 20.8 | 2.75 to 3.0 | 6.00 | 0.999 to 1.000 |

- Off, the walk is the walk before the row: `k_off` against part 1's `f60`, 18 of 18 shots within 7.4 of 255.
- On at 70 ms, S5's walk shows the 60 walk's scenes at equal wall time: 19 of 19 of `f60`'s shots have a shot of
  `k_on70` within 20.4 near their time (`wallcmp.py`), where the walk with the row off (`slow70`) differs by 44 to
  62 in its shots near 35, 45 and 55 s: another scene.
- The row changed in play at 70 ms (`k_sw`, `RX_VK_MENU_SCRIPT`): off, on at 30 s, off at 75 s. The ceiling reads
  3.00, 6.00, 3.00 and the speed 0.47, 1.000 and 0.51 in the windows that hold no change.
- An Everbay Coast stage at 70 ms with the row on, twice (`k_st70`, `k_st70b`), against the stage at 60 with a shot
  every 45 presents (`k_st60f`): the speed is 1.000 in the stage at steps of 4.25 to 4.5. Kirby is on the same path
  shot for shot, takes the same coin (3125) and ends against the same ledge after 9 s with the stick held into it
  (`k_st70_sheet.jpg`). The enemy wakes and chases in all three; its place differs by about its own length between
  the 60 run and the 70 ms runs, and between the two 70 ms runs as much, so the runs neither show nor rule out a
  change in it.
- 0 flashes in 1339 presents with the row on at 70 ms (`RX_VK_FLASH=1`, `k_fl70`).
- 30 alone at 45 ms slept kept its speed here too (`k_30_45`: 20.7 presents a second, 1.000), as `slow40at30` did:
  the sleep is no stand-in for the UHD 620's frames of four vsyncs at 30 (below), so that pair says nothing.

**Not checked.** Steps of four to six 60ths (Keep speed under 20 FPS) against a boss, a mouthful form, a minigame
with a timer, a thin wall or a fast projectile: real play at under 20 frames a second, which is why the row is off
unless chosen. A step past the ceiling: a frame longer than six vsyncs still falls back to a step of 1 (`k_on100`),
so a hitch of over 100 ms is a short slow motion with the row on, as one of over 50 ms is without it. The row gives
back a 6.0 by its value: if the game itself wrote 6.0 while the row held it, turning the row off would write 3.0
over the game's (the game was seen to write 3.0 and the constructor's 60.0 only). Frame generation at 30: it does not run without a window, and the runs are headless (it measures
the game's frame time itself, `gpu/vk/vk_framegen.cpp`, so 2x should show 60; not seen). A window, V-Sync, a 144 Hz
screen. A boss, a mouthful form, a minigame with a timer. Windows, NVIDIA, Intel. The row at 30 on a PC that does not
reach 30 was only simulated (`slow40at30`). A card that sits between 30 and 60
(none here: the UHD 620 below is under 30 at every size but the smallest).

**On the Intel UHD 620** (the T480s of "handheld on a slow GPU", Mesa, an x86-64-v3 build of this tree; S5's walk,
handheld, on the frame clock, 330 s, 450 s at 720 lines; the walk's second half, in the town; `work/runs/dohko/i26_*`):

| scene (`HOS_SCENE_HEIGHT`) | Frame rate | presents a second | game speed | GPU ms a frame | frames of 22-30 / 30-40 / over 40 ms |
|---|---|---|---|---|---|
| 640 x 360 | 60 | 24.0 to 33.8, mean 28.4 | 0.95 to 1.00, mean 0.989 | 20.6 | 31% / 50% / 19% |
| 640 x 360 | 30 | 24.2 to 29.6, mean 26.1 | 0.93 to 1.00, mean 0.987 | 21.5 | 6% / 68% / 27% |
| 960 x 540 | 60 | 23.0 to 24.2, mean 23.9 | 0.97 to 1.00, mean 0.992 | 29.9 | 0% / 33% / 67% |
| 960 x 540 | 30 | 16.7 to 26.2, mean 19.7 | 0.61 to 1.00, mean 0.751 | 29.3 | 0% / 19% / 81% |
| 1280 x 720 | 60 | 14.5 to 17.6, mean 15.6 | 0.53 to 0.67, mean 0.572 | 39.5 | 0% / 0% / 100% |
| 1280 x 720 | 30 | 14.5 to 18.0, mean 16.2 | 0.52 to 0.69, mean 0.595 | 40.5 | 0% / 0% / 100% |

- **At 60 nothing changed there**: 23.9 presents a second at 960 x 540, as before the change (23).
- **Under 30 the row at 30 is worse than 60.** At 960 x 540 the GPU's time is the same, and the game loses a sixth of
  its frames and a quarter of its speed. The frame table (`RX_VK_FRAME_TRACE`, `i26_540_*_prof/frames.csv`) says
  why: at 60 the frames last two vsyncs (67%), three (31%) or four (2%); at 30, two (24%), three (27%) or four (49%).
  Half the frames are then longer than the ceiling's three vsyncs, and those get no full step. `slow40at30` on the RX 7900
  XTX (40 ms slept at the present) did not show it: 23 presents a second at a speed of 1.000. A sleep at the present is
  no stand-in for a slow GPU here. So the row's help and the README say to leave it at 60 on a card under 30.
- **At the 30 edge the row evens the frames out and no more.** At 640 x 360 this laptop makes 24 to 34 frames a
  second (the CPU's limit: the GPU's time is 21 ms). At 30, two thirds of the frames last 30 to 40 ms, where at 60
  they are spread over 22 to over 40; the speed is the same.
- **The report's lag is the slow motion under 20.** At 1280 x 720 the game runs at 0.57 of its speed at either choice.
  Only a higher ceiling (above) gives the speed back there: the next table.

**Keep speed under 20 FPS on the UHD 620** (the same laptop, walk and measure, an x86-64-v3 build of the tree with
the row; `HOS_KIRBY_KEEP_SPEED=1`; 600 s at 1080 lines; `work/runs/dohko/i26k_*`, `sum26.py` there makes the lines):

| scene | Frame rate | Keep speed | presents a second | game speed | GPU ms a frame | frames of 2 / 3 / 4 / 5 / 6 vsyncs |
|---|---|---|---|---|---|---|
| 1280 x 720 | 60 | off, before (`i26_720_60`) | 14.5 to 17.6, mean 15.6 | 0.53 to 0.67, mean 0.572 | 39.4 | 0% / 37% / 58% / 4% / 1% |
| 1280 x 720 | 60 | off, again | 14.4 to 19.0, mean 17.2 | 0.52 to 0.70, mean 0.626 | 38.9 | 0% / 63% / 37% / 1% / 0% |
| 1280 x 720 | 60 | **on** | 14.4 to 16.1, mean 14.7 | 1.00, mean 1.000 | 39.1 | 0% / 7% / 92% / 1% / 0% |
| 1280 x 720 | 30 | on | 17.8 to 19.0, mean 18.4 | 1.00, mean 1.000 | 38.1 | 0% / 87% / 13% / 0% / 0% |
| 960 x 540 | 60 | on | 16.7 to 23.4, mean 21.6 | 1.00, mean 1.000 | 29.5 | 22% / 59% / 19% / 0% / 0% |
| 960 x 540 | 30 | off, before (`i26_540_30`) | 16.7 to 26.2, mean 19.7 | 0.61 to 1.00, mean 0.751 | 29.3 | 24% / 27% / 49% / 0% / 0% |
| 960 x 540 | 30 | **on** | 17.0 to 25.7, mean 21.1 | 1.00, mean 1.000 | 28.3 | 41% / 24% / 35% / 0% / 0% |
| 1920 x 1080 | 60 | on | 11.1 to 11.4, mean 11.2 | 0.99 to 1.00, mean 0.999 | 77.0 | 0% / 0% / 0% / 84% / 15% (1% longer) |

- **The slow motion is gone.** At 1280 x 720 the game runs at its own speed at 14 to 15 frames a second, where it ran
  at 0.57 to 0.63 of it; at 1920 x 1080, at 11 frames a second with steps of five and six. No line of any run has a
  speed under 0.99 in the walk's second half, no run logged another ceiling, and no log has an error.
- **The frames a second are not more.** The row gives the speed back, not the frames: 14 frames a second is still 14.
- **The 30 row's loss under 30 is gone with it.** At 960 x 540 and 30, a third of the frames still last four vsyncs,
  and each now gets its step: speed 1.000 where it was 0.751. It is still no gain over 60 there (21.1 against 21.6
  presents a second), so the Frame rate row's help stays as it is: under 30, leave it at 60.
- **Presents a second do not compare between these runs to better than about 15%.** The row off twice at 1280 x 720
  gave means of 15.6 and 17.2 with the same GPU time; what moves is the CPU's share of a frame (`render_ms` 33.5 and
  28.2, 38.6 with the row on: `sum.py`). And the walk's presses are timed by presents, so with the game at its own
  speed Kirby walks further on the same presses and the scene is not the same one. So the 14.7 with the row on
  against 17.2 off, and the 18.4 at 30, are not a cost or a gain of the row. The speeds are what these runs measure.

### 2026-11-26: issue #28, 5.1 chosen and the game plays stereo

The report: the Speaker layout on 5.1, and the game plays from the front pair only. The log had `device sink on mix 0,
2 channels (0 1 0 0 0 0)`, the output opened 5.1, and `SetDownMixParameterEnabled` unimplemented.

What the game does (its sound engine at `0x80588880`, read in the lifted code): it acquires a final mix of six buffers
(two when a byte of its own settings says so), then adds the device sink with a constant two (`mov w4, #2`, the input
table `{0, 1}`), then calls `SetDownMixParameter` and `SetDownMixParameterEnabled` on it. It never calls
`GetActiveAudioDeviceChannelCountForOutput` or `AcquireAudioDeviceNotificationForOutput`, and it never removes and
re-adds its sink. So nothing the host answers makes it mix for six speakers. A 75 s S5 walk with
`HOS_AUDIO_CHANNELS=6` and a temporary log of the final mix's six buffers: only buffers 0 and 1 carried sound, buffers
2 to 5 were 0 in every second (`work/runs/i28/base6.txt`). The engine pans in stereo. Hooking the engine into
surround (finding where it keeps its output mode) was left out: unknown work, and not what the game was made to play.

Built (`host/nn_audio.c`, marked `inhale`): `au_out_channels` opens the output stereo when the speakers are 5.1 and the
device sink has fewer than six inputs, so Windows or a receiver can spread the stereo (upstream's game, with six
inputs, is unchanged). The renderer thread now opens the output at the renderer's start rather than when the renderer
opens, because this game adds its sink after `OpenAudioRenderer`. The two down-mix calls are HLEs that do nothing:
on a two-input sink there is nothing to mix down. Runs (`work/runs/i28/s5.sh`): `fix6` (`HOS_AUDIO_CHANNELS=6`) logs
`the game's device sink has 2 channels: the output is stereo` and dumps two channels, at the same levels as `base6`'s
front pair (RMS 2081 and 2038 against 2078 and 2036). `fix2` (`HOS_AUDIO_CHANNELS=2`) is stereo as before. Test:
`tests/test_audio_sink_channels.py`.

### 2026-11-26: issue #30, the post office's present code, cancelled at once

Issue #30 says that a password typed in the post office of Waddle Dee Town is cancelled as soon as it is asked for.
The cause is in the import list, not in the game.

**The cause.** The game asks for a text through `nn::swkbd::ShowKeyboard`, the console's full-screen software keyboard
applet, of which this port has none. Its five `nn::swkbd` imports (`MakePreset`, `SetGuideTextUtf8`,
`GetRequiredWorkBufferSize`, `GetRequiredStringBufferSize`, `ShowKeyboard`) were generated stubs, and
`a64_unimplemented` answers 0, which is success, having written nothing. The game allocated its answer with
`GetRequiredStringBufferSize`'s 0 bytes, `ShowKeyboard` returned 0 without writing, and the game read a text of no
characters back: its own "the player cancelled" path.

**What the game does with the answer** (`main +0x807a0d20`, the wrapper that calls those five: `MakePreset` with
preset 0, the guide text, two allocations at 0x1000 alignment, `ShowKeyboard(&string, &arg)`, then the result):

- the `nn::swkbd::String` it is given is 16 bytes: at +0 a guest `uint16_t*` to write the answer into, at +8 how many
  bytes it may hold. The answer goes there as UTF-16 with its 0 unit (the game scans the buffer for the 0; no length is
  written anywhere else), and its own copy stops at 0x17F units;
- the result: 0 is accepted, and a nonzero one with `result & 0x3FFFFF == 0x29F` is `nn::swkbd::ResultCanceled`.

The `KeyboardConfig` the other three build is passed to `ShowKeyboard` and nowhere else, so this port reads none of it:
`MakePreset`, `SetGuideTextUtf8` and `GetRequiredWorkBufferSize` stay stubs, and the keyboard's text is the overlay's
own, translated like the menu's (`gpu/vk/menu_i18n_inhale.h`, "Accept" and "Enter the text").

**The fix.** Two HLE functions in `host/kirby_swkbd.c` and an overlay of the renderer's:

- `GetRequiredStringBufferSize` answers 0x1000 bytes: 0x800 UTF-16 units, four times the 0x17F the game reads, and
  what the game allocates its answer with;
- `ShowKeyboard` takes the keyboard up and waits, as the console's applet takes the screen: the window's thread puts
  the characters and editing keys in the Insert menu's own queue (`host/rx_backend.c`, `take_text`), the text is edited
  there (printable ASCII alone, the menu's glyphs; Backspace, Delete and the caret's keys; Enter accepted, Escape left),
  and each frame is drawn and presented by `gpu/vk/kirby_swkbd.cpp` (MkwVkRenderer's `swkbd_frame`, "version 46").
- The frame is `present_image(nullptr, ...)`, the start-up screen's route: the window's image cleared, the overlays on
  it, which `vk_menu.cpp`'s `menu_record` draws (the Insert menu stays closed under it). No new Vulkan path and no
  new thread: the game's own presenting thread waits in the HLE and presents.
- No window to draw on (`HOS_HEADLESS=1`, no swapchain): the game hears the cancel at once, as before, so a scripted
  run reaches the same place it did. A minimized window is not a cancel: the keyboard stays up with what was typed and
  presents nothing until the window is shown again, as the start-up screen presents nothing then (`window_size`, 0x0;
  `dev.swap_extent` is not cleared on a minimize). `HOS_SWKBD=<text>` answers with that text's printable ASCII and no
  frame at all.

**After review** (the first version of the fix):

- The renderer never set `swkbd_frame` and `swkbd_close` in its table (`fill_replay_table`), so the host called
  nothing, took it for "no window" and still answered a cancel at once: the bug itself, everywhere but `HOS_SWKBD`.
  The test had a stand-in for the frame and could not see it; it now checks that every function of `MkwVkRenderer` is
  set there or in `init_body`. `vk_replay.cpp` declares the two functions itself: `kirby_swkbd.h` brings `vk_ui.h`, and
  Dear ImGui's headers are not on that file's include path.
- A controller alone was stuck on the keyboard: only Enter and Escape ended it, and the Insert menu stays closed under
  it. The buttons the Switch's A and B are bound to now accept and leave, as the menu's confirm and back
  (`vk_menu_keys.h`), on a fresh press: the A that chose Present Code, still held, does not accept. The game's thread
  reads no pads while it waits there, so `host/nn_hid.c` gives the keyboard a read of its own, `kirby_pads_poll`
  (nothing while another window is in front, unless the pads count there).
- Enter is bound to A, and `ShowKeyboard` returned on its key-down: at the game's next read it was a fresh A press,
  which could dismiss the message after the code. The keyboard now stays up until Enter, Escape, every key bound to
  one of the game's controls (a letter typed last, Space; not a mouse button) and the pad's two buttons are let go, and
  for one frame more in any case: that frame's present runs `menu_tick`, which takes the
  Insert menu's own record of the key (on Windows `host/display.c` notes every key-down for the menu), so an Escape
  tapped between two frames does not open the menu once the keyboard is gone.
- `menu_tick` returned at its top while the keyboard was up, so the window thread's key presses waited in their queue
  and the pad's state went stale: once it closed, the Escape that left it opened the Insert menu, and the Enter, Q, E
  and arrows typed acted on its rows. It now takes the keys and the pad as always and returns only before acting on
  them; its other work (fullscreen, the output's countdown) goes on under the keyboard.
- `present_image` can wait on V-Sync or a fence: the game thread's virtual core is given up around each frame
  (`hos_vcore_away`), so the guest threads sharing it run meanwhile.
- Smaller ones: a minimized window was meant to cancel but went on presenting (`dev.swap_extent` stays set), and is now
  kept up with nothing presented; the FPS counter sat under the menu's banner while the keyboard covered the menu; the
  Accept and Cancel prompts were left out when the text fit at no size; and `HOS_SWKBD` passed UTF-8 and control bytes
  to the game a byte a unit, which now keeps its printable ASCII alone.

**Checked.**

- `tests/test_kirby_swkbd.py`: `host/kirby_swkbd.c`'s editing keys, its answer (UTF-16, NUL-terminated, capped by the
  string's size and by 0x17F), the wait (a frame an iteration with the core given up, the focus on only while it is up,
  closed once, kept up until Enter or the pad's button is let go), a controller's accept and leave, the result codes,
  `HOS_SWKBD`, `nx2/standalone.py` hooking both functions where it used to stub them, the renderer's table setting
  every function, and `menu_tick` (cut and compiled) taking the keys typed into the keyboard. It fails on the source
  before the change, naming the import that answers nothing, and it fails when the answer's 0 unit is left out.
- The back end alone compiles (`INHALE_VULKAN_HEADERS=/usr/include RX_VK_ONLY=1 python -I nx2/build.py --standalone`),
  and `host/kirby_swkbd.c` compiles with gcc and clang `-fsyntax-only -Wall -Wextra`.

**Not checked.**

- A run in the game: whether the game's own call reaches a thread that may wait (it presents the picture itself), and
  the keyboard's look in a window, at 16:10 and in HDR. The player's code has not been typed in yet.


### 2026-11-26: issue #31, ReShade presets do nothing

Issue #31 says that no preset of **Graphics, ReShade preset** changes the picture. The row's status stayed "Waiting for
the gameplay scene" at all times.

**The cause.** Upstream records a preset (`reshade::record`, `gpu/vk/reshade/fx_runtime.cpp`) in one place only: on
its own game's gameplay upscale output, after the network that draws it (`vk_draw.cpp` `upscale_picture` and
`finish_upscale_picture`: one of that game's two network keys, or a cooperative-matrix network reading and writing one
format). This game never draws one. Its scene goes into the window texture by one Copy draw (section "the footer's
render lines", "What draws this game's picture"), and its network under 720 lines reads an RGBA8 picture, which that
rule refuses.

**Where the preset goes.** The scene (`#358`, B10G11R11) holds the picture tone-mapped by ScreenFilter (0 to 1) when
Copy samples it, and the HUD is drawn into the window texture after Copy: what `record` takes (a B10G11R11 picture, SDR)
and where upstream records it ("before the HUD"). `gpu/vk/kirby_reshade.h` tells that draw as the footer's record does
(`kirby_route::copy_drawn`: Copy's program, into a target of the last present's texture size that is not of the
scene's format, sampling first a picture of the scene's format), with ReShade on. `draw()` then ends the pass and
records the preset on the scene in place, after DLAA's commands (`temporal_pre_bloom`) and before Copy's pass begins.

**The scene is read again next frame.** S5's pass trace (`work/runs/dohko/i26k_1080_on.txt`, frame 299): the frame's
first post pass, `7e8ae0b3b6d8fe1e` (960 x 540, before the lighting pass writes the scene), samples the scene the frame
before left, and its result reaches the lighting pass through `dcd996bb80fa0089` and `0e5ad7fb90cfe6e9`. A preset left
in the scene would reach the next frame's lighting, and a colour grade could build up there. So the scene is copied
aside before the preset (`feedback::keep`, `gpu/vk/vk_feedback.cpp`, the copies of "coloured discs on a Radeon 780M")
and copied back when Copy's draw ends (`feedback::Draw`'s destructor, which ends the pass first). Two copies of the
scene a frame while a preset draws; none while it is preparing or waiting (`record` false: the kept copy is given up).

The preset binds a pipeline and descriptors of its own: Copy's draw sets all of its again (`cb.reset()`, as after
DLAA's). Its descriptors are pushed again only when `same_desc` is false, so the preset runs only then; for this Copy
it always is (the draw before it is the tone map's, or another picture's). `upscale_picture` and `fx_runtime.cpp` are
as upstream has them.

**Runs** (RX 7900 XTX, headless, S5's walk, 90 s each, shots every 600 frames; `work/runs/i31/`, `run.sh`):

| preset | log | shots against Off |
|---|---|---|
| Warm (1) | `recording 1 pass(es) at 3840x2160 before the HUD (SDR)`, then at 5120x2880 | blue down about 12 of 255, red up 2 to 5 |
| Cool (2) | the same | blue up about 10, red down 3 to 6 |
| Serfrost (Recommended) (7), the first Clarity look | `recording 1 pass(es) at 5120x2880` | green up about 20: a brighter, more saturated look, as the preset is meant to be |
| HDR Vibrance (4) | `This preset requires active Native HDR` | no change (upstream's rule in SDR) |
| Depth View (5) | `waiting for gameplay depth (no current camera)` | no change |

The HUD, the dialog box and the text drawn over the picture are the same in each. Two runs with no preset drawn differ
by 3 to 6 of 255 on average (the walk's timing); the colour presets by 8 to 20.

**Known limits.**

- Depth View and Depth Haze wait for gameplay depth: `temporal_reshade_depth` is filled by upstream's camera capture,
  which knows the other game only. Not looked into here.
- Under 720 lines the game's network (or the blit in its place) draws the scene into the window texture instead of
  Copy: no preset there.
- A frame whose scene goes through a pass into an RGBA8 picture before Copy (seen in an older trace, `a1440.txt`,
  program `c5defd56e2c80848` at the title) is not the draw either: no preset on such frames.
- A preset is prepared for the scene's size (`Scene` in `fx_runtime.cpp`): when the dynamic resolution steps, the new
  size is prepared again (1.9 to 15 ms off the game's thread), and the preset is left out of the frames meanwhile.

**Checked.** `tests/test_kirby_reshade.py`: the rule (`kirby_reshade.h` compiled as it is: the Copy of the scene into
the window texture and every refusal), `draw()`'s order (asked after `temporal_pre_bloom` and before any `begin_pass`,
only when `!same_desc`, the pass ended, the scene kept before the preset, the keeping given up when the preset did not
record), and `feedback::keep` cut from `vk_feedback.cpp` against stand-ins for Vulkan (the scene copied aside after a
barrier, copied back after the pass ends; a scene that cannot be copied into is not kept). It failed before the fix
(`kirby_reshade.h is missing`), and fails when the keeping is taken out or `keep` does not arm the copy back.

**Not checked.** The copy back in the game (no shot shows the next frame's lighting pass); the Compare panel switching
presets live (headless: no menu); a window, HDR on, Windows, NVIDIA, Intel.

### 2026-11-26: HDR in this game

A report on v0.5.1 (Windows 11, RTX 3080): "HDR is still broken (highlights get crushed and contrast is like on 300%)".

**The picture this game presents.** ScreenFilter tone-maps the scene to 0..1 and Copy draws it into the window texture,
RGBA8 (section "issue #1, what a DLAA-class anti-aliasing would have to work with"). The game presents that texture as
`RGBA8_SRGB` over an RGBA8 image: its bytes are sRGB-encoded. It never asks `nn::vi::QueryDisplayHdrStatus`
(`host/nn_vi.c`), so it never presents upstream's RGB10A2 PQ picture: it has no HDR of its own.

**Expanded was decoded twice.** `do_present` made the view the present's passes read (`direct_view`) in the picture's
format, sRGB, so the sampler decoded it to linear. That view feeds `framegen_scale` (its uncropped path) and
`framegen_hdr`. The HDR pass's Expanded (`hdr_encode.comp` mode 0) takes an sRGB-encoded picture and decodes it itself
(`srgb_to_linear`), so the picture was decoded twice. Mid grey (sRGB 0.5) came out at 0.038 of the paper white instead
of 0.214: a dark picture with far too much contrast, as reported. Upstream's game presents UNORM, so upstream never takes
this path. Frame generation already read the picture through `present_view` (the image's own UNORM format, its bytes as
they are). The fix makes `direct_view` that same view (`present_view`'s `format_out`). `source_srgb` is then false, and
the colour-vision SDR pass decodes the encoded values itself, as it does for a UNORM picture. The SDR present without a
pass is a blit of the image and does not use the view.

**Native and the tone mapper are hidden.** Native tells the game its display is HDR10 and passes the game's PQ codes
through. This game would go on presenting its SDR picture, which then takes the same expansion as Expanded. Its tone
mapper row (PsychoV35) replaces upstream's game's tone map in the scene, which this game's scene never meets. So with this
game the HDR row offers Off and Expanded (`menu_option_set`: the row's top is Expanded and its help speaks of Expanded
alone), a saved Native runs as Expanded for the run (`oot_rows_hold`, as the other game's rows; the file keeps its
value), and the tone mapper is one of the other game's rows (`is_oot_row`), held at Vanilla. The HDR contrast row's help
drops its sentence on Native.

**Checked.** `tests/test_kirby_hdr.py`: `present_view` and `do_present`'s view, cut from the source against a
`texture_view` that makes a view in the picture's format unless one is asked for. An sRGB picture on an RGBA8 or BGRA8
image is read as UNORM, not called sRGB, and Expanded's decode puts mid grey at 0.214 of the paper white. A UNORM
picture and Native's RGB10A2 are read as before. Before the fix: `FAIL: a RGBA8_SRGB picture on a RGBA8 image: read as
RGBA8_SRGB, Expanded shows mid grey at 0.038 x paper white, not 0.214 (decoded twice)`. The rows (`is_oot_row`,
`env_override`, `saved_value`, `oot_rows_hold` and `menu_option_set`'s branch, cut from the source): with this game the
HDR row stops at Expanded, a saved Native runs as Expanded and is saved as Native, the tone mapper is held at Vanilla,
and both help texts are this game's. With the other game they are as before. Each of the four menu lines taken out
fails the check.

**Not checked.** The picture on an HDR display (none here): the reporter's screen, at Sharpness 0 and above 0, and
HDR contrast 100% and 150%. The log line `the SDR picture expanded to HDR10` says which path runs.

### 2026-12-03: issue #42, the allocator overwritten after many threads (issues #4 and #8 too)

The report: v0.7.0 on Windows 11 (RX 9070 XT), a new game, closed after 953 s in Point of Arrival on entering a
building where a cutscene starts. `FATAL: indirect jump to an address with no function at 0x7ae53d3000` on
`MainThread`, `lr` 0x807913f8. Issue #8 (v0.2.0, 1461 s, the second stage) and issue #4 (v0.1.1, 412 s, a job worker's
`free`) have the same record: `x0` 0x82c1fb50, a vtable read from heap data.

**What was overwritten.** 0x807913f8 returns from `f_806831d0`, the game's `malloc`: it takes the thread's current
allocator and jumps to its vtable's +0x18. The allocator was the static default one at 0x82c1fb50 (the static at
0x82c1f9f0 + 0x160; `f_80681ba0` stores its vtable 0x82bbd520 there). At the stop its first word was 0x78850600a8 (in
#8 0x7881bda1d8): a heap allocator object, not a vtable. That word is the first word past the game's
`nn::mem::StandardAllocator` at +0x118, but the SDK's allocator is 0x38 bytes and lifted: not the writer.

**Who wrote it.** `f_8091d0c0` gives a thread its allocator context. The game's main keeps a pool of 56 contexts of
0x30 bytes on its stack (the pool at `[0x82c39c60]`, its free count at +0xc70, the free list at +0xab0). A thread's
first allocation pops one, with no check for an empty pool, and keeps it in a TLS slot allocated with the destructor
`f_8091d020`, which clears the context and pushes it back. Our `nn::os::AllocateTlsSlot` (`host/hos_thread.c`, and
upstream's to this day) dropped that destructor and nothing called it, so each thread that ever allocated took a context
for good. Once the 56 are gone the pop reads in front of the free list, into the last context's own fields; the sixth one
back is its current allocator, 0x82c1fb50. The thread then uses the static allocator's address as its context, and the
next allocator it makes current is written over the static's vtable. Every allocation after that jumps into heap data.

Measured (gdb on the free count, the first boot for 240 s, headless): HEAD's pool went from 56 to 25, one context per
thread that allocated, the opening movie's eight threads (`MoviePlayerMain`, `MediaExtractorW`, `MovieVideoInput`,
`AudioDecoderThr`...) among them, and never back. Each cutscene movie takes about eight more: the crash comes a few
movies in.

**The fix.** `AllocateTlsSlot` keeps the destructor per slot (`FreeTlsSlot` clears it), and `thread_main` calls each
slot's destructor with the ending thread's value when it is not 0, the slot reading 0 during the call, before the SDK's
thread exit hook (nnmusl's teardown) and while the thread holds its virtual core. That nn::os runs them once, in slot
order, after the thread function returns is from memory of Atmosphere's libos, not checked; whether it also calls one for
a value of 0 is not known (this game's destructor returns at once on 0). With it the same run made 7 destructor calls as the movie's threads ended and the pool
came back from 26 to 32. Threads that end by `svcExitThread` (`host/hos_svc.c`) still call none: this game imports no
`nn::os::ExitThread`.

**Checked.** `tests/test_tls_destructors.py` cuts `thread_main` and the TLS slot section from the source: a thread with
values in a slot with a destructor, one without and one holding 0 ends with one call, to the destructor with its value,
the slot reading 0 in it, on a virtual core and before the exit hook; after a `FreeTlsSlot` it calls none. Before the fix: `guest calls at the thread's end: 0`,
`FAIL: a thread's end does not call its TLS slots' destructors as nn::os does`. Each of the fix's five changes undone (the
call, the destructor kept, cleared at a free, the slot cleared, the test for 0), and the call moved after the exit hook or
after `hos_vcore_away`, fails the check.

**Not checked.** The crash itself was not reproduced here (it needs some 56 thread ends, about a quarter of an hour of
play with cutscenes); Windows; the other game's threads (its slots' destructors now run too). Left as it was then: a slot
freed and allocated again kept the values threads set under its old owner, and such a thread's end handed its stale
value to the new owner's destructor; issue #43 zeroes the slot in every thread when it is handed out.

### 2026-12-04: issue #43, a hint movie started again overwrites its own heap

The report: nightly-107 (b061f8a, with the #42 fix) on Windows (RTX 4090 laptop), twice in Treasure Road after a retry.
Both records read `0x7fbfffff7fbfffff` as a pointer: `NuCachedSource2` at lr 0x844941e0 (`x23` 0x82c0d88c), and
`MoviePlayerMain` in `nlibsdk::heap::CentralHeap::MakeCache` (lr 0x841aaa0c), whose heap control block was all
`0x7fbfffff`. In the log: the session's first `nn::movie::Initialize`, the stage's hint movie, `nn::movie::Finalize`
from `SceneManager` (the retry), the next movie's decoder ready, the crash.

**Reproduced here** (headless, gdb, `work/runs/i43`): the first boot, the opening movie, Point of Arrival's "Jump" hint
movie, pause, Return to Title Screen, Continue, the hint again. HEAD crashed at that third movie start with the
reporter's `NuCachedSource2` record (same lr, `x23`, and the `0x7fbfffff` words over the movie's `StandardAllocator`).

**The cause.** `nn::movie::Initialize`, `IsInitialized` and `Finalize` are free functions of `nn::movie`, an OS-facing
namespace, so the lift stubbed all three (`[a64] unimplemented import _ZN2nn5movie10InitializeEv`): the SDK's
`Initialize`, which counts the library's users and allocates its TLS slot with `nn::os::SdkAllocateTlsSlot`, never ran.
The slot number (0x84e5e2a0, copied to 0x82c0d88c) stayed 0, and slot 0 is the game's allocator-context slot of issue
#42. Every movie thread (`MediaExtractorW`, `NuCachedSource2`, `AudioDecoderThr`...) wrote its own pointer into the
game's slot, losing its context, and since #42 its end handed that pointer to the game's context destructor
`f_8091d020`, which pushed it into the game's pool of 56 contexts. Measured: in the opening movie alone the destructor
was called with 0x7af0cdf008 (twice, from two threads) and 0x7aebbd7040, both inside the movie's heap; a thread of the
hint movie popped 0x7af0cdf008 again as its context. A context handed out is written by the game, and here that memory
belonged by then to the movie that came after; which write puts the `0x7fbfffff` words there was not traced. Before #42 the same pointers were
never pushed, but each movie thread still lost its context (part of the pool loss #42 measured on movie threads).

**The fix.** The three `nn::movie` functions join `LIFTED` (`nx2/standalone.py`): they reach no system service.
`nn::os::SdkAllocateTlsSlot`, lifted until now, took its slots from the lifted `TlsManager`'s table, which the runtime's
`FreeTlsSlot` never clears, and its destructors were never called: with `Initialize` running, each movie after a
`Finalize` would have taken a new slot, and the 15 SDK slots run out after 13 movies. It is now an HLE on the runtime's
table (`host/hos_thread.c`), searching 31 down to 17 as the SDK does and keeping the destructor, so `FreeTlsSlot`,
`GetTlsValue`, `SetTlsValue` and the thread's end agree on it. Both allocations zero the slot in every live thread
first, as `nn::os::AllocateTlsSlot` does (`ThreadManager::SetZeroToAllThreadsTlsSafe`, read in the SDK in the game
image). Measured on the fix, same path: the movie's slot is 29 at every start and is freed by each `Finalize`; the movie
threads' pointers go to slot 29; the context destructor is called with contexts only; five movie starts and stops, no
crash. The SDK slots 31 (`nn::fs`) and 30 (`nn::gs`, destructor 0x844522e0) now come from the same table, and slot 30's
destructor now runs at a thread's end as on the console.

**Checked.** `tests/test_tls_slot_reuse.py`: on fake modules the lift leaves the three `nn::movie` functions lifted and
hooks `SdkAllocateTlsSlot`; the TLS slot section cut from the source gives a slot freed and handed out again with a
thread's old value at 0 and no call of the new owner's destructor with it, the SDK's slots in 31..17 and never the game's,
a freed SDK slot taken again and read as 0, and 15 SDK slots before `ResultOutOfResource` (where the console's search
aborts instead). A thread's end reads a slot's destructor before its value, so a slot handed out again while the thread
ends never gives the new destructor the old value. Before the fix it failed on
the lift (both checks), on the stale value and its destructor call, and on the missing HLE. Each of the zeroings undone,
the SDK range widened to 16 and `Initialize` stubbed again each fail it.

**Not checked.** Treasure Road and a retry by dying (the path here is the first stage and the title screen); Windows; a
game that uses more than 15 user TLS slots (they now share the table's top with the SDK's; the console keeps them apart,
0 to 15 and 17 to 31).

### 2026-12-04: issue #32, a DualSense on a cable slows the game down

Issue #32: with a DualSense on a cable the game stutters and runs slowly, and an Xbox 360 controller does not. The
v0.8.0 sync brought upstream's f9fb74496 (the speaker's sound search reads a few spots, not 64 KB a buffer), and a
200 s S5 walk on aubox (RTX 2080, cabled DualSense) went from 7320 presents to 8400 with it. With `HOS_PAD_SPEAKER=0`
the same walk gave 11640, the full rate. So the slowdown came from the speaker being open at all.

**The cause.** `host/pad_speaker.c` (upstream's) opens the pad's audio endpoint while any sound class plays there, and
every class defaults to a value other than Off. The classes are upstream's game's sounds (Navi's voice, the ocarina,
pick-ups...), which `host/audio_source.c` finds by their archives' names under `Sound/Resource/`. This game has none of
them: none of 53 run logs under `work/runs` has the "sounds classed" line. The speaker plays only classed sounds (`host/nn_audio.c` writes
the others to the TV), so it had nothing to play here. The class rows are hidden here (`gpu/vk/vk_menu.cpp`), so a player could not
switch them Off. Every cabled DualSense therefore had an open endpoint, fed and routed every frame, that played silence.

**The fix.** `settings()` counts the classes only for upstream's build (`hos_game_is_oot`). For this game the speaker
stays shut. The headphones in the pad's jack still open it with **Headphones on the controller** at All sound (the
default), because that route plays this game's whole mix. `HOS_PAD_SPEAKER=1` still opens it for a test.

**Checked.** `tests/test_pad_speaker.py`, mode `this_game`: on this game's build a wired DualSense is left alone (no
endpoint, no report), headphones plugged in open it with the whole mix, and pulling them out closes it again. It failed
before the fix (the endpoint opened). With the line made unconditional, upstream's modes fail.

**Not checked.** A DualSense in the game: the 44 against 58 frames a second are the sync's measurement with
`HOS_PAD_SPEAKER=0`, which this fix matches when no headphones are plugged in. Upstream's HD Haptics stream
(`host/rumble_renhdrum.c`) does not depend on the speaker and is not touched.

### 2026-12-16: the port to upstream 4, milestone 1 (the Rust builder and the game side, `be663a08a`)

Upstream 4 replaced `nx2/` with a Rust builder (`builder/`, `inhale-builder`) and moved its game's code into `game/`
behind `game.h`. Branch `port/v4` follows it in milestones (the plan: M1 `be663a08a`, M2 `8cc807971` and on to
`v4.1.0`); `main` stays on upstream 3.2.0 until the last one passes the release checks. This is M1.

**Where this game's pieces went.**

- The read stage: `game-files/src/kirby.rs` (the data title, its name by title id, what its romfs must hold) and
  `build-driver/src/kirby.rs` (a dump's `aoc/` linked into the game folder, a .nup's data titles unpacked there, a
  dump named by its `main.npdm` program id). `SUPPORTED_BUILD` is this game's `395fc326`; upstream's game no longer
  builds with this builder. `language.txt` offers the game's 13 languages, not upstream's 16.
- The lift: the five SDK functions that stay lifted (`LIFTED`: the vibration file reader, issue #2; `nn::movie`'s
  three, issue #43) are left out of the stubbed imports by one `(inhale)` line in `hle.rs`; `hos_system_resource_size`
  comes from the NPDM in `lift/src/whole/files.rs`.
- The hooks: `nx2/kirby_far.py`'s three patched branch words and `nx2/kirby_wide.py`'s six after-hooks are sites of
  this game's own table, `game/sites/395fc326.../sites.toml` and `locations.toml` (each placed by a masked signature,
  two by `in`), with their callbacks in `game/kirby_sites.c`. The far sites are now a call into the host for each far
  object where v3 changed a word: in a 70 s profile of the S5 walk their function and callbacks took 35 of 727K samples
  (17 ms). `builder/crates/sites` reads a build's own `sites.toml` beside its locations and drops another build's
  outcome lines (two `(inhale)` changes). On this game's image no core site of upstream's is placed, and upstream's
  text patches (`edits/src/patches.rs`, gated on `e0f3ccfa`) place none: they are a few decoded instructions a patch,
  as signatures are, so they need no stand-in as v3's `nx2/oot_patches.py` did.
- The shader list: `build-assets/src/kirby/census.rs`, a child of upstream's census that reads its BNSH walk, with
  this game's NDSR and its `.cmp` files (a u32 size and an LZ4 frame, `kirby/mod.rs`). On this game's files it writes
  v3's `inhale_shaders.bin` byte for byte (54264 programs from 66064 stages) in 11 s.
- The button icons: `build-assets/src/kirby/prompts.rs` (v3's `nx2/kirby_prompts.py`), drawn with upstream's icon code
  (`prompts::icons`; the keyboard's icons through one `(inhale)` constructor). Every file has v3's size and layout. The
  glyphs are upstream's rasterizer's, not FreeType's, so the pixels differ at the icons' rims: a mean of 0.2 to 0.4 of
  255 in the labels, 0.4 to 0.9 in the font cells. The keyboard's variants have a few icons fewer, because upstream's
  key table maps some keys to icons v3's did not.
- Both assets are kept while what they are made from keeps its hash: a second build of the same folder takes 1 s.

**Not ported at M1: the packaging.** `packaging/gui/inhale_builder.py` and the release scripts drive
`nx2/make_game.py`, which no longer imports here (the sync took the modules it reads), and upstream's launcher flow
changes again at M2 (`8cc807971`: build and play share one path, the launcher owns updates). The player window, the
release scripts, `packaging/recomplauncher.json`, the builder-folder refusal of #45, and the removal of `nx2/` move
to M2. Until then three checks fail for that reason alone: `tests/test_make_game_builder_folder.py`,
`tests/test_packaging_env.py` and, in `tests/test_lifter.py`, inhale-builder's two tests that read a root
`recomplauncher.json`. A release's `inhale-builder` unpacks its sources into the user's cache, so its tools folder
is never the install folder, and upstream's own refusal of a game folder inside the tools folder does not meet #45's
case: the player window's `Inhale.exe` beside the game's `inhale.exe` is the packaging's to keep apart.

**Checked.** The strict suite: 727 passed, 8 skipped, and the three failures above. `cargo test --workspace`: those two
tests and `tests/release_recomplauncher.rs` (the same file) fail, the rest pass; the census, prompts, sites, read
stage and title each have tests made from v3's checks; those of the census, the prompts, the kept-lifted functions and
the sites fail with their rule broken. A build from the dump:
9 hook sites placed, no patch, the shader list and the five faces' icons made. The S5 walk on this PC's two GPUs against the v0.8.2 walks: on the RX 7900 XTX
both runs 21 of 21 shots, none over 30; on the iGPU each run matches one of v0.8.2's two runs (the two timing paths
seen before), the other from present 3000 on.

**Not checked.** A .nup build (no .nup of this game on this PC); Windows; the icons in the game on each face (the
walk plays with the default face).

### 2026-12-16: the port to upstream 4, milestone 2 (build and play share one path, `8cc807971`)

Upstream's #2762 made `inhale-builder` the program a player starts: it lives in a version folder, builds the game
into `builds/default` there (`build --profile P --game X`), and plays a profile (`--profile P`), bringing the game up to
date first by a fast check; RecompLauncher runs it for both (exit codes 120, 121, 123). This fork follows it.

**What moved.**

- `packaging/recomplauncher.json` has upstream's shape (section 10); the packager reads it there (`(inhale)` paths).
- The player window drives `inhale-builder` (`check`, `build --profile`, play) on RecompLauncher's profile, so the
  window's game and the launcher's are one; it has no game folder to choose, which ends #45's case. It copies a v0.8
  Windows game folder's saves into the profile at the first Play; the builder copies v0.8's Linux saves and
  RecompLauncher's old install's itself.
- The release (`packaging/release.sh`, section 10) makes upstream's self-contained `inhale-builder` for each system and
  RecompLauncher's zip; the AppImage and the Windows packages carry it with the window. `nx2/` is removed, and the
  sync has no stand-in left to keep.
- Upstream's `694ae5820` (#2769, in the next milestone's range) is brought over early: at `8cc807971` `release dry-run`
  still called the builder's `sources` and `compile`, which #2762 had moved under `dev`.
- The rename's slice rule takes a hex start (`f[0x428..0x433]` before a byte string), which upstream's sources pack
  writes.

**A known upstream bug at this revision: every Play prepares the shaders again.** The fast check
(`build_driver::play::rebuild_reason`, `shaders::would_prepare`) does not take the preparation the build made, nor the
one the last start made: each start says "the shaders are to be prepared again" and runs the preparation before the game
(from the driver's cache, so here about 17 s of a 70 s run; the build's own took 83 s). The build logged its program
cache in `~/.cache/inhale/shaders/`, the start's preparation its journal under `~/.cache/inhale-builder/shaders/`: not
looked into further. Upstream's own tests of the fast check fail here and in upstream's tree at `8cc807971`
(`play::tests::ensure_built_builds_only_when_the_check_says_so`,
`the_fast_check_says_up_to_date_and_each_change_needs_an_update`), and upstream fixed the fast check's shaders after
this revision (#2766, #2781, #2889, in milestone 3's range); left as it is here.

**Checked.** The strict suite: 762 passed, 10 skipped, and `tests/test_lifter.py`, which fails on upstream's three cargo
tests alone (the two above and inhale-builder's `a_player_s_commands_take_the_profile_and_the_environment_s_places`, all
three failing in upstream's tree at `8cc807971`). `cargo test --workspace`: those three. The rename reports 0;
`third_party/` is as its notes say. A build from the dump with this tree's builder (`dev build`): 9 hook sites placed.
The S5 walk on this PC's two GPUs against the v0.8.2 walks: on the RX 7900 XTX the second run 20 of 20 shots, none over
30 (the first, on a fresh folder, prepared the shaders at its start and reached 12); on the iGPU one run matches
v0.8.2's second run but for 2 shots (3300 and 3600), the other differs from present 3000 on, the camera a little
elsewhere on the same picture: the two timing paths of before. `packaging/release.sh linux` on this PC (not in the
container): the file is checked usable, both dry runs pass; that file built the game from the dump into its own version
folder in 2 minutes (9 hook sites, the prebuilt game Rust) and played it headless through the builder on a scratch
profile, 3189 frames in 60 s, the v0.8 Linux saves copied into it.

**Not checked.** `release.sh windows`, the installer and the Windows zip; the AppImage itself and the container build;
the window on a real desktop; a .nup build; RecompLauncher.

### 2026-12-16: the port to upstream 4, milestone 3 (the mod API, `674489ddf`)

Upstream's `d984fd704` (#2822) moved the game side and the whole mod API into Rust and TypeScript: the settings are
the game's (`settings/settings.toml` in the profile, `[[settings]]` rows of each mod's `mod.toml`, read by the host
and the renderer from the game's snapshot, `game/settings_abi.h`), the hook sites are tables (`game/sites/sites.toml`
and each mod's `sites.toml`), and the Insert menu's ImGui is gone for the painter (`gpu/vk/vk_paint.h`).

**This game is a system mod, `game/mods/kirby`.** Its `sites.toml` holds the 9 sites of `builds.395fc326` (the far
camera's three, the wide view's six), each an engine callback in C (`host/kirby_sites.c`, installed by
`game_core::kirby` through `host-sys`'s `kirby` module); its `mod.toml` holds the 9 rows that were the renderer's
(`gpu/vk/menu/kirby_*.cpp` before), each under the key it had in `inhale_options.ini`; its `strings/` holds their
texts in the 13 languages (`tests/test_kirby_strings.py`), from `gpu/vk/menu_i18n_inhale.h`, which is gone with
`tests/test_menu_i18n_inhale.py`. Upstream's game has none of the 9 sites, so the mod is held back there; this game
places none of upstream's core sites, so every other mod with sites is held back here. `builder/crates/sites`'
repository test leaves the mod out of upstream's build, and its `tests/kirby_repository.rs` checks it on this one.
The game's own table of placed sites (`game-sites`' `PLACED`, made from the core's builds) lists this build too
(`site_table::Tables::own_builds`, `game-sites/src/kirby_tests.rs`): without it the game took this build for one no
table names, held back no mod (the shadows, sprint and widescreen mods ran here, their sites never reached) and said
the kirby sites were not placed. The fov mod, which has no site, still starts and stops at once: this build has no
`camera.setFovScale`.

**What moved with it.**

- The settings: the host reads a row through `HOS_SETTING`/`HOS_SETTING_START` (`host/kirby_option.h` keeps the
  environment switch over the row). The renderer reads Depth of field in `gpu/vk/menu/kirby_settings.cpp`; the Frame
  rate is read from the snapshot where it is used (`vk_menu.cpp` `fps_cap_now`, which the replay's thread calls:
  upstream's `tests/test_framegen_auto_dlss.py` found the menu's value read there without its lock).
- The old file: upstream reads `settings/settings.ini` once into `settings.toml`; the player window copies a v0.8
  `inhale_options.ini` there when the profile has neither. Upstream's `shadow_resolution` (this game's Shadow
  resolution before) is the held back shadows mod's key now, so this game's row, `kirby_shadow_resolution`, starts at
  Auto: a player's choice is not carried.
- HDR's Native is held at Expanded on this game, as before, now in `MENU_SETTINGS(core)` and the other game's branch
  (`tests/test_kirby_hdr.py`).
- The rows of upstream's game that are in mods without sites show on this game until the next milestone, where the
  menu leaves the renderer and a filter keyed on the build has its place (`tests/test_mic_rows_hidden.py` is retired
  until then): v0.8 hid the microphone rows, Field of view, Text speed and size, Camera speed, Skip title and opening,
  Damage taken, the transition autosave, the cheats, Grass distance and the controller speaker's, and their mods start
  here now. Their reads of the game are keyed on upstream's build (`game_core::layout::BUILD`); the API calls a
  script mod makes for that game's features are not available here (`system/fov` stops at its first). The Ultrawide
  row's text for this game ("the HUD and menus are stretched with it") is upstream's again.
- The Walk key (Caps Lock) is upstream's sprint-walk mod's now (`game_walk_read`), and the mod has Sprint's two sites,
  which this build does not place: the loader does not hold it back here (`native_not_here`, an `(inhale)` exception,
  `api/src/loader/kirby_tests.rs`), so Walk works as in v0.8 and the Sprint row shows and does nothing (its reads of
  the game are asked only while it is on). Its texts say Link.
- The software keyboard (`gpu/vk/kirby_swkbd.cpp`) draws with the painter, over the menu; its keys come from the
  game's controls (`game_binding`). This game's default keys are `binds::KEY_DEFAULT_KIRBY` (`kirby_tests.rs`),
  chosen at the settings' load when the image is this build (`game_core::kirby::running`, the generated image's id),
  so upstream's tests, which run with no image, see upstream's table.
- RecompLauncher writes `settings/launcher.ini`, and its Prepare has a Compile all shaders option.
- The Linux program is `Inhale`, as upstream named it (`Inhale.x86_64` before).
- Discord's presence is off (`game/mods/discord`, an empty application id): upstream's id is upstream's.
- The crash record holds the guest trap the game noted, at 576 (`host/hos_crash_record.h`, issue #4), and the crash
  window says it (`guest_trap`).
- The translator's stamp holds this fork's two headers that change what is translated
  (`shader_stamp.rs` `INHALE_FILES`): every player translates once at this update, which the sync's own changes to
  `vk_shader.cpp` would ask anyway.
- The rename keeps the other game's item named like upstream (`Item_Longshot` and its rows in the cheats mod), the
  mods' format lines and hash seeds (`longshot content pack 1`, `longshot content place`: content's vectors and the
  ids of a player's placements hold them), the FSR 3 patch's `LongshotHud`, and a program named with its version
  (`(longshot v3.0.9)` is no mark); `build-driver`'s bug report read a log's version 2 letters late.
- Upstream's default mod repository is upstream's game's: none here (`modtool` `DEFAULT_REPOS`). The fake game of
  `modtool`'s tests is upstream's game, so it leaves this mod's rows out of the menu; its Discord example, the menu's
  checks of `docs/user/` and the website's schema are skipped where their part is missing.
- The build needs VMA's headers (`INHALE_VMA_HEADERS`, as upstream's builder asks).
- Of upstream's `de8dee94e` (#3110, the next milestone's range), the hunk of `host/hos_file_windows.c` that
  `tests/test_utf8_paths.py` asks for is brought over early, as upstream wrote it.
- From here the game starts only from the builder (`inhale-builder play`, upstream's "Only the builder starts the
  game"): a headless walk plays a scratch profile under `work/` with the walk's saves in its `saves/`.

**Checked.** `tests/run_all.py --strict`: 795 passed, 1 failed, 12 skipped (Windows-only and a Vulkan 1.3 device). The
failure is `tests/test_lifter.py`, upstream's own: clippy's `collapsible_if` in `build-core/src/sandbox_linux.rs` and
`sysmod-cheats`' tests not compiling, both upstream's text, and upstream's 3 failing `cargo test`s
(`installed_versions_reuse_their_own_builds_with_one_profile`,
`a_mod_written_off_the_first_time_is_installed_over_without_replace`, `the_repository_s_lock_and_the_table_agree`),
which fail the same in upstream's tree at `674489ddf`.
`cargo test --workspace` fails those 3 alone; clippy with that one lint allowed is clean. The rename has nothing left
and `third_party/` is as its notes say. A build from the dump places the 9 kirby sites; a start holds back the
shadows, sprint and widescreen mods ("not available for your game version") and starts `system/kirby`. S5's walk
on the XTX matches v0.8.2's shot for shot (mean difference 0 to 3 of 255, as two v0.8.2 walks differ); on the iGPU
its first 9 shots match, and later ones follow another path, as the two v0.8.2 walks there also differ from each
other (the step the game takes depends on the time a frame took). The iGPU's presents, 22 a second against 27 for
v0.8.2 that day, are the PC's of the day: the M2 build walked the same day gives the same, at game speed 1.0.

**Not checked.** Windows (the release's checks, at the last milestone); the player window and RecompLauncher building
a fresh folder; the rows of upstream's game in mods without sites, which still show (the next milestone); a run
with audio; the Walk key in the game (a headless script presses pad buttons alone); a v0.8 RecompLauncher player's
settings (upstream's builder carries an older file from the game folder it builds, `builds/default`, and v0.8's was
`Inhale/` in the install folder: they likely start at the defaults, while the saves are found).

### 2026-12-17: the port to upstream 4, milestone 4 (the menu leaves the renderer, `2500534d8`)

Upstream's `2500534d8` (#3208) took the Insert menu out of the renderer: `vk_menu.cpp`, `vk_menu.h`, `gpu/vk/menu/` and
`vk_ui_theme.h` are gone. The menu is the `system/menu` mod's alone; the renderer keeps the settings that are its own in
`gpu/vk/settings/` (`ON_SETTINGS(name, keys...)` in place of `MENU_SETTINGS`, `renderer_option_set` in place of
`menu_option_set`, `record_overlays` in place of `menu_record`), and its UI's frame is `vk_ui.cpp`'s `ui_tick`, which
asks the game (`host->ui_begin`) whether the menu is open. `MKWVK_API_VERSION` is upstream's 96 plus one, 97.

**Upstream's game's rows and mods on this one.** v0.8 hid the rows of upstream's game in the renderer's menu
(`oot_rows`, `kirby_row`, `controls_shown`); they are hidden again, by a list in `game/crates/api/src/kirby.rs`:

- `HELD`: upstream's mods made for its game alone, with no hook site that would hold them back here (Area names, the
  controller speaker's sounds, Damage taken, Field of view, Grass, Heart containers, Skip title). The loader holds
  them back as "not available for your game version: it is made for another game" (`loader/scan.rs`, one `(inhale)`
  line), so the Mods tab lists them and their rows are not the menu's.
- `HIDDEN`: rows of mods that run here, by mod and key (`*` for a whole mod: the cheats): the microphone's, Sprint,
  Camera speed, the ocarina's notes and the HUD toggle's binds, the hookshot's, a DualSense's notes and HD triggers,
  the transition autosave and Skip cinematics, Render resolution and dynamic resolution, the Upscaler's DLSS rows,
  the Game frame rate cap, frame generation's pacing, the grass renderer's, and the HDR tone mapper. Each row's
  `shown` is false on this game (`settings/service.rs` `publish_menu`, one `(inhale)` line), so the menu lays it out
  nowhere while its value and its zip with the declarations (`inhale-game` `startup_rows`) stay.

Both are keyed on the build (`game_core::kirby::running()`), so upstream's game sees every row and mod
(`api/src/loader/kirby_tests.rs`: a mod held and a row hidden on this build and not on upstream's, through the
loader's start and the menu's publish; and every listed mod and key is still one of `game/mods`, so a rename upstream
makes is caught). Upstream's new fog mod is held back by its own site (`fog.paletteLinked`, not placed here).

**What moved with it.**

- `gpu/vk/menu/kirby_settings.cpp` is `gpu/vk/settings/kirby_settings.cpp`, with a header: which game runs
  (`kirby_option_set`, called first by `renderer_option_set`), HDR's Native held at Expanded (`kirby_hdr`, in
  `ON_SETTINGS(core)`), the frame rate cap (`kirby_fps_cap`, first in `vk_stats.cpp`'s `fps_cap_now`) and Depth of
  field (`ON_SETTINGS(kirby, "depth_of_field")`). Upstream's `settings/options.h` gains the `dof` field.
- The software keyboard (issue #30) draws through the painter (`kirby_swkbd::draw(paint::List*, w, h)`, in
  `record_overlays` after UI's frame, which it asks for by itself: `start` is true while it is up) with its own
  colours, and while it is up `ui_tick` tells the menu nothing and drops the keys queued for it
  (`tests/test_kirby_swkbd.py`). Its prompt names both inputs: the renderer no longer knows which was used last.
- `vk_lang.cpp`'s `kGameLangs` is this game's 13 languages, as before.
- RenHDrum's new per-pad links (a cable's and Bluetooth's, four of each, `Link`) take each player's values as the
  shared stream's did (`last_of`, `fed_of`, read through `last_for` and `fed_for`); a mod's rumble (`input.rumble`) and
  the Test vibration row reach every pad (`tests/test_rumble_per_player.py`).

**A milestone 3 regression, fixed.** The Game language row's values were numbered by upstream's 16 languages
(`game_languages::STOCK`), while the host (`host/nn_applet.c`) and the row's choices (`kGameLangs`) list this game's
13: from Nederlands on, a choice saved another language's code (Nederlands saved `pt-BR`, which the host does not
have, and a builder's `nl` was the row's Japanese). `game_languages::row_stock` numbers them by this game's list on
this build (`kirby::LANGUAGES`; `api/src/game_languages/kirby_tests.rs` reads both C tables).

**Checked.** `tests/run_all.py --strict --jobs 12` reached 812 of its 818 checks before the PC ran short of memory: 797
passed, 15 failed. Ten fail the same in upstream's tree at `2500534d8` and are left out (`PROVENANCE.md`); the other
five were this fork's checks on the new code, repaired (`pacing_policy` and `game_image_arg`, upstream's, take a stub of
the fork's one-line hooks; `feedback_copy` takes the lean pass check's `at`, which is `*at_pass`; `device_policy` takes
upstream's line again; `rumble_per_player` the new layout). `cargo test --workspace`: upstream's two of before
(`the_repository_s_lock_and_the_table_agree`, `installed_versions_reuse_their_own_builds_with_one_profile`) and the
menu's layout test, which upstream's new `menu-button` mod breaks in upstream's tree too and upstream's `6b21da7b4`
(#3248, in v4.0.0) repairs. Clippy: three warnings in upstream's code, which v4.0.0 has fixed. The rename has nothing
left and `third_party/` is as its notes say. The suite again with `--jobs 6`: 806 passed and `test_lifter` and
`test_lifter_semantics` ran past their 600 s, each building the workspace while the other held cargo's lock. Alone,
`test_lifter_semantics` passes and `test_lifter` fails on clippy's `large_const_arrays` in the generated
`settings_abi.rs`, which upstream's 294 rows already pass the limit with, and once on `build-core`'s
`one_copy_per_profile_among_threads_and_other_profiles_at_once`, upstream's as it is, which passed five runs of five
after. A start holds back the 7 listed mods and the fog mod, and starts
`system/kirby` and the rest as before. S5's walk on the XTX matches v0.8.2's shot for shot in both runs (mean difference
under 1 of 255 after the first shot); on the iGPU one run matches v0.8.2's first run at every shot (under 4), the other
follows the iGPU's second path from shot 10, as v0.8.2's two walks there do. A first walk taken while another program's
build loaded the PC (load 33, 35 to 49 presents a second on the XTX) walked elsewhere: a walk needs an idle PC.

**Not checked.** The menu and the Mods tab in a window (a headless walk shows neither); Windows.

### 2026-12-17: the port to upstream 4, milestone 5 (`v4.0.0`)

Upstream's `v4.0.0` (`b518d140`), 100 commits after milestone 4. What it brought that touches this fork:

- **`MKWVK_API_VERSION`** is upstream's 98 plus one, 99: upstream's `page_written` (`MkwVkHost`) and
  `display_refresh_mhz` (`MkwVkRenderer`) come first, this fork's members after them, as before.
- **The lifted image's regions** (`A64Image` `region_*`, `builder/rt/a64.h`, `lift/src/whole/files.rs`): this fork's
  `system_resource_size` stays last.
- **Ray tracing** for upstream's game (`gpu/vk/vk_rt_*.cpp`, `rt_*.h`), built on its scenes (lamps, materials,
  lights). Its rows default to Off; `vk_draw.cpp`'s pipeline note keeps upstream's lit-variant test with this fork's
  own-key one (`!own_key && (...)`, the form `tests/test_pipeline_share.py` reads).
- **New rows of upstream's game**, hidden here as milestone 4's (`kirby.rs` `HIDDEN`, 47 now): the ray-tracing preset
  and its seven rows, Anti-aliasing (upstream's game's own pass, found by its programs' keys), the aiming rows (Invert
  aiming X and Y, Mouse aim sensitivity) and Ocarina controls. The new `system/save-slots` mod is held back by its own
  sites, as the widescreen, shadows and fog mods are; Fill title screen is the widescreen mod's.

**Checked.** The rename has nothing left, `third_party/` is as its notes say. `tests/run_all.py --strict --jobs 6
--timeout 2400`: 838 passed, 15 failed. Eight fail the same in upstream's tree at `v4.0.0` and are left out
(`PROVENANCE.md`); `test_aim_invert.py` imports `test_pads_after_menu.py`, which this tree left out at `v3.1.1`, and is
left out with it. Five were this fork's checks on the new code, repaired: `pipeline_share` (above), `pipe_by_program`
(the lit variants' fields and `jobs_push_late` in its stand-ins), `tls_destructors` (`hos_fp_native` and
`a64_fpn_mxcsr`), `kirby_save_commit` (`hos_movie_opened`), and `hygiene`, which takes upstream's Graphics rows' texts
with their en dashes (the translations' keys, `game/mods/graphics/mod.toml` and its test). `test_lifter` fails on
upstream's alone: clippy's `type_complexity` in `settings/service.rs` `MenuShared` and `ffi-gen`'s check that every
function of `host/game_host.h` has a comment (`rx_menu_open`), both as upstream has them. `cargo test --workspace`:
those and the widescreen mod's check that the renderer names none of its programs (upstream's `vk_rt_gi.cpp` does),
upstream's; and the menu's cost test, which fails here and passes in upstream's tree: one frame of the search (the
133rd) takes 2.7 to 2.9 ms here against 1.0 there, with the menu's sources the same and with or without the kirby mod.
One unrelated line more in `search.tsx` moves it out (1.0 ms): the script engine's work falls in another frame here
(likely its garbage collector, after this tree's other allocations), not a slower search. Left as it is.

The build places this game's 9 sites. S5's walk on the XTX matches v0.8.2's shot for shot in both runs (under 1 of 255
after the first shot, but for a hint bubble one shot early: 3.2); on the iGPU one run follows v0.8.2's first path (3 to
7 from shot 9, Kirby a step apart), the other milestone 4's second (under 3), and both differ at shot 5 (about 21), as
v0.8.2's own two walks there do. The log holds back save-slots as well, and on the iGPU the Mods tab's script is warned
of once at the start (2 to 3 ms of a frame; 8 is a fault).

**Not checked.** The menu and the Mods tab in a window; Windows.

### 2026-12-17: the port to upstream 4, milestone 6 (`v4.1.0`)

Upstream's `v4.1.0` (`73526462`), 124 commits after `v4.0.0`, the port's last milestone. What it brought that touches
this fork:

- **`MKWVK_API_VERSION`** is upstream's 101 plus one, 102: upstream's `ui_hits` (`MkwVkHost`) comes first, this fork's
  members after it, as before.
- **The game's reverb, delay and biquad filter effects** (#3476, `host/nn_audio.c`), ported from Eden's renderer and
  checked against the console's sample for sample. They answer every delay call this game imports, so this fork's own
  delay (HeyListen's, `delay_frame`, `K_DELAY`) is gone with its check, `tests/test_audio_delay.py`; upstream's
  `test_audio_effects.py` checks the new one. `HOS_AUDIO_NO_EFFECTS=1` turns them off.
- **The builder's own windows** (`0859fd036`): a setup that finds the player's copy, a first build's progress page, a
  small rebuild window, shown on a desktop unless `--output text` or `json` says otherwise. This fork's player window
  starts the builder with `--output json` and is unchanged. Upstream's logo, which the rename had brought in as
  `builder/crates/ui/images/inhale.png`, is this fork's icon there, and the brand art its game's start screen and menu
  mark read (`assets/branding/longshot-hero.png`, `longshot-standalone.png`, #3548, under a path the sync leaves out)
  is this fork's icon at the renamed paths (`PROVENANCE.md`). The windows' title face is Longshot Display (Encode
  Sans, renamed by its makers under the font's licence): the rename had made the family name the windows and the game's
  UI ask for "Inhale Display", which the file does not hold, so the face fell back. The rule keeps "Longshot Display"
  now (`scripts/rename_full.py`, `tests/test_sync_rules.py`).
- **The power menu's Save** (`game-core` `save_now.rs`), which asks upstream's game's save manager for an autosave, and
  Restart's and Quit's "Save and ..." choices, which wait for it. This game has no such request: on it the Save row is
  hidden (`kirby.rs` `HIDDEN`, 49 now) and the menu leaves Save out while that row is not shown
  (`game/mods/menu/src/kirby.ts`, read only while the menu is open, as the menu's closed frames must read nothing;
  `menu.test.ts`'s check of the power menu with no Save row). Restart and Quit ask as they did at `v4.0.0`. Mouse turns
  items (upstream's row of items) is hidden too.

**Checked.** The rename has nothing left, `third_party/` is as its notes say. `tests/run_all.py --strict --jobs 6
--timeout 2400`: 873 passed, 1 failed. Five were repaired on the way: `byte_compile_tracked` (the delay check gone),
three where upstream's checks now compile code that holds this fork's calls, stubbed there: `test_pacing_policy`
(`kirby_fps_presented`), `test_audio_voice_played_count` (`fx_mix_released`, as upstream's own audio checks stub it),
`test_xinput_xbox_mode` (`kirby_npad_split`, `hos_sdl_pad_player`), and `test_lifter`, whose build of the game side
reads the brand art above. `test_lifter` fails on upstream's alone: modtool's check that a system mod inspects the mods
beside it wants a share of the frame budget of 0.25 (2 ms of 8) where #3472 made the budget 50 ms (0.04), and fails the
same in upstream's tree. Upstream's clippy warnings and `ffi-gen`'s missing comment of milestone 5 are fixed there.
`cargo test --workspace`: that one; the menu's cost test (milestone 5's search frame, 2.3 ms against 2.16, passed in the
suite's own run and in 2 of 3 runs alone, with another program building on this PC) and a build-driver check of the work
folder's lock (`work_folder_busy`, 5 of 5 alone) once each. The build places this game's 9 sites. S5's walk on the XTX
matches milestone 5's shot for shot in both runs (under 0.6 of 255). On the iGPU both runs end with Kirby standing
elsewhere than milestone 5's and v0.8.2's runs did, and apart from each other (32 of 255 between the two, 45 against the
earlier runs from shot 10); the pictures draw as they should, at milestone 5's speed (27 to 29 presents a second). Where
the walk takes Kirby on the iGPU has followed its timing since milestone 2. The log warns of the menu's and the Mods
tab's scripts once each at the start, on both GPUs now (2 to 3 ms of a frame; 50 is a fault).

**Not checked.** The builder's new windows on a desktop, the menu and the Mods tab in a window; Windows.

### 2026-12-18: this game's .nup refused by upstream 4's reader

The setup window, given this game's .nup, said "directories or files not reachable from any title". The file's game
title (`04004d300c5ae001`) has a romfs record with no children (count 0), and the 14 child slots after it name folders
(`basil`, `font`, `gfx` and the rest of a romfs): 2423 folders and 9386 files that no title holds. The game's files are
in its data title (`01004d300c5af001`), whose tree is whole, and an extracted dump of the file has an empty `romfs/`.
v3's `nx2/nup.py` had the same check but ran it only with `--verify`, so v0.8 built from this file; upstream's
`game-files` reader runs it at every open. Every build of the port's milestones read the extracted dump folder, so none
met it. `check_tree` now leaves such records unread (`(inhale)`, `records_no_title_reaches_are_left_unread`, which
failed with that message before); its checks of ranges, a folder inside itself, a child of two folders and a title's
parts outside its root stay.

**Checked.** `cargo test -p game-files`: 104 passed. On the real .nup, `inhale-builder check` says supported (build
395fc326), and `build --output text` returned 0 in 2:33 (the object cache from earlier builds): the game named with its
icon, 11327 files of the data title linked in. **Not checked.** The game started from that build.

### 2026-12-19: issues #68 and #69, frame generation makes no frames in v0.9.0

At a fixed 2x the FPS counter and RTSS showed 60 in v0.9.0 where v0.8 showed 120 (an RTX 3050 among the reports).
Upstream's #3343 (`a8f1f28c3`, in v4.1.0) holds every frame generation maker, Auto and fixed alike, while
`vk_temporal.cpp`'s `temporal_scene_now()` says no 3D scene was drawn in the frame or the two before (the game's menus,
movies and loading screens). That is told by the game's request for its gameplay upscale, on the other game's routes.
This game asks for its upscale only when its scene is drawn under 720 lines (`kirby_route.h`, `kirby_upscale.h`); at its
full size the scene goes into the window texture by a Copy draw, which tells nothing, so the hold never let go.
Upstream's own note on the PR names this risk ("a novel gameplay upscale path"). `vk_dlss.cpp`'s `dlss_fg_holds`, older
(v0.8 has it), reads the same signal: with DLSS FG chosen beside a temporal Upscaler, each set DLSS-G made none for (no
inputs, as this game gives none at its full size) was held, the menu saying DLSS FG paused, where it means to hold only
on 2D screens. Both now hold for the other game only (`(inhale)`, `menu_oot_rows`): in this game no frame is held for
want of a 3D scene, and the sets DLSS-G does not make go to FSR 3.1 or the built-in one. Stamping `temporal_note_scene`
from the Copy draw instead would give this game upstream's pause on 2D screens too, but the scene under 720 lines (the
network, or the blit in its place) would need its own stamp, or the hold comes back there.

**Checked.** `tests/test_kirby_framegen_holds.py` failed before the fix ("this game, no gameplay upscale asked for:
frame generation held"; with `fg_holds` fixed alone, "DLSS FG paused, the other makers held") and passes after, with g++
and clang++; `test_framegen_holds_2d.py` (upstream's rule, the other game) passes. In the game on this PC (the Ryzen's
own Radeon, 1002:164e, Linux, a window, the walk's input, Frame generation Fixed 2x, `RX_VK_FG_LATENCY_LOG`): v0.9.0's
renderer 1280 presents, 0 made; with the `fg_holds` fix 4416 presents, 2205 made, half of each 10 s from the first.
**Not checked.** NVIDIA, DLSS FG, Windows, RTSS's overlay that came up only after a trip to the menu (#69).

### 2026-12-20: issue #70, a game built from a .nup does not start without the .nup

Since v0.9.0 the game refused to start once the player's .nup was moved or deleted; v0.8.2 did not need it. Upstream
reads its game's romfs in place from the .nup, and three places asked for the file: the launcher's "Your game file is
missing" window when the profile's .nup path is gone (`inhale-builder/src/play.rs`); the fast check, whose stamp of a
gone copy is empty, so `RebuildReason::Game` asked for a build (`build-driver/src/play.rs`, `rebuild_reason`); and the
host, which with no `romfs/` beside the game and a `data/inhale_romfs.idx` there opens the index and checks the .nup
(`host/hos_main.c`). This game reads nothing through that index: its data title is unpacked into `aoc/`
(`build-driver/src/kirby.rs`, `place_nup`), and the code title's romfs is empty (`romfs: 0 files read in place from
...nup` in the log).

The fix keeps the unpacking (upstream's in-place reading for the data title was not taken up): a .nup's build leaves a
game folder that stands alone, as a dump's build does. `place_nup` makes an empty `romfs/`, so the host reads that
folder and never the index; the read stage stages no index of the .nup, lists it for removal at the swap (a folder
built by v0.9.0 or v0.9.1 loses its index at its next build) and keeps that `romfs/` (`RomfsDir::None`). The fast check
takes a gone copy for no reason to build when `kirby::plays_without_copy` (data under `aoc/`, no index in `data/`); a
copy present but changed still builds, and so does upstream's folder. The launcher shows the missing-file window only
when that check says a build is due (a new version, a profile or mods change), with the upscalers the play takes. A
folder built by v0.9.0 or v0.9.1 still needs the .nup until a new version builds it again, as every update does. The
host is unchanged.

**Checked.** `read::tests::a_nup_build_of_this_game_leaves_no_index_and_an_empty_romfs_folder` (a synthetic .nup, its
second title's exefs taken out in the bytes to make it a data title) failed before ("the .nup's index staged for the
game folder") and passes after; `play::tests::a_copy_gone_rebuilds_nothing_in_a_folder_that_stands_alone` failed
before (`Some(Game)` for `None`) and passes after. Each of the gate, the staging's removal, the swap's `remove` and
`RomfsDir::None`, undone, fails one of them. `cargo test -p build-driver` and `-p inhale-builder` pass. **Not
checked.** A build from the real .nup, the game started without it, the launcher's window (its gate is the check the
second test runs).

### 2026-12-30 - Preparing the missing shader and recorded pipelines

With the shipped list, preparation missed one shader translation and 50 recorded graphics states.
A separate first-use wait showed up even for states that had been prepared.

- **Branch capture and lowering.** A relative BRA uses two low bits of the displacement field for its mode.
  The old decoder counted BRA.U's mode as one more byte, so the target failed alignment. The capture and the
  lowering now share a signed displacement decoder. CALL and BSSY retain their own encodings. After a computed
  branch, a branch back to itself ends capture only if both predicates are unconditional.
- **The census.** The layout archives ending in `.arc.cmpbin` use the same wrapper as `.arc.cmp`. The previously
  omitted files supplied 36 more distinct stages and 57 more programs in one local build. Four of those stages
  account for six graphics records. The census recipe changed to rebuild the list once.
- **Recorded texture variants.** A version 2 state with too many texture questions stores its variant but neither
  list. The 44 outstanding records requested 13 variants across 11 programs. For those vertex and fragment pairs,
  a run of one to four direct c2 slots had integer formats. Fully specified records go first. If the variant is
  still missing, try the eligible runs on the unbound program's descriptors, once per program and variant.
  An already typed or absent base can be translated with nothing bound. Translate with the selected slots,
  keeping the generated code in memory. The actual descriptors must produce the recorded variant before the
  translation can be saved or used. If a trial needs a new unbound base, its modules stay private until the
  requested variant is confirmed. Unknown combinations still count as missing. The list format stays the same.
- **Ready pipelines.** In one attack, three states differed from the prepared ones only in the instance divisor
  left behind on a stream the vertex shader never reads. Those bindings are absent from `build_graphics`.
  The load-at-create cache now ignores divisors on unused streams in memory. A match still requires the
  same program object, including in the diagnostic fast path. Two owners can keep two handles. A replay
  records the key of a handle it took, so it can find it again after other draws or a change of replay thread.
  When the next note would use an equivalent handle already held for that object, the loader skips the
  driver call. Cold or deferred probes cannot satisfy the check. The original keys still identify disk
  records, deferred states and predictions.

**Checked locally.** On an RTX 5080, Windows, with separate empty Inhale caches, a shared driver cache and
`dev prepare --compile-shaders most`, the original prepared 54,264 shader programs with one failure and noted
10,124 of 10,174 shipped graphics states. With these changes all 54,321 programs translated and all 10,174
states were noted. The driver built 9,781 distinct noted graphics pipelines (previously 9,732) and the same
378 compute pipelines. Both recovered variants also present in a separate play cache matched its compiled
SPIR-V for both stages. All 11,951 graphics records from the shipped list and one local recording together
were prepared in a separate replay. These are counts for specific inputs. A route or setting can introduce
other states, and a frame can stall even when all of its pipelines are already compiled.

On the same Windows PC, two runs of a scripted attack used the shipped list without the player's recording.
The original renderer waited for three pipelines for 8.38 ms in frame 2,501. With the change it waited for
none. The renderer's frame interval went from 27.54 to 18.25 ms. The host's present returns were already
16.63 ms apart in the original and were 16.69 ms apart in the second run. The two intervals are measured
at different points in the frame and do not establish an improvement on the display.

With a previously warmed, expanded cache, neither build waited for pipelines during the attack or a separate
walk (frames 900 through 4,860, about 60 frames per second in all four runs). For the attack the two runs
loaded 2,092 jobs each at program creation and kept 9,435 and 3,968 graphics pipelines respectively. For
the walk both loaded 2,046 jobs and kept 9,376 and 3,928. This is a count of retained handles. The longest
interval during the level transition was shorter in one comparison and longer in the other.

The prepared list does not cover every route. A separate play session added 107 distinct graphics notes
in its first 21 minutes. The renderer still reported waits. This session had no matching baseline run.

On a Windows integrated RDNA 2 GPU, the same preparation noted 10,174 of 10,174 shipped graphics states.
The driver built 9,781 distinct noted graphics pipelines and 258 compute pipelines. The original reported
31 outstanding translations and the new run reported 30. All 30 belong to the network the renderer already
leaves out on that device. Its device policy is unchanged.
