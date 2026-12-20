# Inhale

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

**Kirby and the Forgotten Land running natively on Windows and Linux, without emulation.**

[Download](https://github.com/mario-ttide/Inhale/releases/latest) | [Status](#project-status) |
[Install and play](#install-and-play) | [What you need](#what-you-need) | [Build from source](#build-from-source) |
[How it works](#how-it-works) | [Licence](#licence)

Inhale turns your own copy of *Kirby and the Forgotten Land, Nintendo Switch 2 Edition + Star-Crossed World* into a
Windows or Linux program. The game's code is translated and compiled **on your PC, from your own copy of the game**;
the graphics are redrawn with Vulkan. It is a work in progress.

> [!IMPORTANT]
> This repository **does not contain the game, keys or a ready-made program**, and it does not explain how to get
> them. You need your own copy. Everything the build makes (the game folder, its program and caches, your saves)
> comes from your game and stays on your PC. Never share those files, and don't ask for them in the issues.

## Project status

Early. One player has played it by hand on Linux; the Windows installer has been tested on one PC.

v0.4.0 drew the scene black in play, on every graphics card (issues #18 and #19), and was withdrawn: use v0.4.1.

v0.4.0 and v0.4.1 showed the save icon but kept nothing: each start began from the progress of before v0.4.0
(issue #24; not a problem of permissions). v0.5.0 saves again. The last session played on v0.4.x is still
in a work folder. To keep it, close the game and replace what is in the save with it **before the first start of the
fixed version**; starting v0.4.x again first replaces it with the old save:

- Windows: replace what is in `user\save\<id>\` with what is in `user\save-work\<id>\`. `user` is in the game's
  folder; a fixed version installed into a new folder needs the files in that folder's `user\save\<id>\`.
- Linux: the same in `$XDG_DATA_HOME/inhale` (`~/.local/share/inhale`): `save-work/<id>/` into `save/<id>/`.

`<id>` is the one folder there named with 32 letters and digits. Only the last session is in it; earlier v0.4.x
sessions are lost.

| What | Status |
|---|---|
| Opening, title screen, the first world's stages and its boss, several special stages | ✅ Played through, at 60 fps |
| Later worlds | ❓ Not played yet |
| Mouthful forms | ⚠️ Up to v0.6.0 Scissor-Lift Mouth and Ring Mouth were drawn wrong: a tiny, misplaced face, a pale flat body (issue #27). Fixed in v0.7.0, checked by hand on an AMD card on Linux; the other mouthful forms that drew the same way are not yet checked |
| Star-Crossed World stages (the Switch 2 Edition's) | ⚠️ The first one played. Up to v0.2.0 its crystal covering vanished for single frames in a jump or a camera turn. Fixed in v0.3.0 |
| Sound, music, movies and keyboard | ✅ Work |
| Long sessions with movies | ⚠️ Up to v0.7.0 the game could close after a while of play (issues #4, #8, #42): each thread that came and went, a cutscene's or a hint movie's among them, kept some of the game's memory bookkeeping until there was none left. Fixed in v0.8.0, together with a stage's hint movie that closed the game when it started again after a retry (issue #43, in the nightly builds after the first fix). Checked headless on Linux, five hint movies started and stopped; not yet played for hours |
| Typing a text the game asks for (the post office's present code) | ⚠️ New in v0.8.0: the keyboard is Inhale's own, drawn over the picture, and the PC's keyboard types into it (a controller accepts or leaves it). Up to v0.7.0 the game was answered at once with nothing, so it said the code had been cancelled (issue #30). Not played by hand yet |
| Saves | ⚠️ v0.4.0 and v0.4.1 kept no progress from one start to the next (issue #24). Fixed in v0.5.0; see below to bring back the last session's |
| Controllers | ❓ Few reports yet. Rumble is played since v0.2.0, not yet felt on a pad in play. Local co-op with one controller per player: new in v0.4.1, not yet tried with two controllers. A DualSense on a cable ran at some 44 frames a second up to v0.8.1 (issue #32): its own speaker was opened and fed, though this game sends it nothing. Now its speaker stays off, and headphones in its jack still play the game's sound. Not yet tried on a DualSense |
| Ultrawide (21:9, 32:9) and other shapes | ⚠️ New in v0.5.0: the world wider, the HUD, menus and movies at their own shape in the middle. Tried at 21:9 and 32:9 without a screen of that shape (the picture checked, not the play). 16:10 and 4:3 fill the screen too, the HUD and menus at their own shape, a little in from the top and bottom (up to v0.5.1 their right edge was cut there; up to v0.6.0 they were drawn too high, by 11% at 16:10). Up to v0.7.0 the menus' 2D effects were stretched on an ultrawide screen and some clipped texts were cut in the wrong place, and at 16:10 a figure's card had two dark lines above and below it. At 16:10 the 3D figure on its card is drawn 11% larger than at 16:9 |
| ReShade presets | ⚠️ Up to v0.7.0 no preset changed the picture: the row said "Waiting for the gameplay scene" at all times (issue #31). Fixed in v0.8.0: a preset now colours the 3D picture, not the HUD. Warm, Cool and Serfrost (Recommended) checked on an AMD card on Linux; the other looks and a preset of your own go the same way, not tried. Not with the scene under 720 lines (handheld's smaller scene sizes). Depth View and Depth Haze still wait for the game's depth; HDR Vibrance needs native HDR (not tried with this game's Native) |
| HDR | ✅ **Graphics, HDR** offers Off and **Native**. Native is the game's own light: the 3D scene before the game's tone curve, its lights up to your display's peak and the rest of the picture, HUD included, as the game grades it at the paper white, drawn in 16-bit float and sent as HDR10. Checked on an HDR display at 7680 x 2160, switched on and off in play. Expanded (the finished SDR picture stretched to HDR) is gone: a saved Expanded starts as Native. A bright box around the world map's stage banner with Native is fixed. The first start after this update translates the shaders again. The HDR tone mapper stays hidden |
| Frame generation | ⚠️ **Auto** works. A fixed **2x** and up can freeze the game for a few seconds now and then (seen on Linux with an AMD card) |
| Linux | ✅ The AppImage, tested on CachyOS with an AMD Radeon RX 7900 XTX (Mesa). It also starts in clean Ubuntu 22.04 and Fedora |
| Windows | ✅ The installer, tested on Windows 11 with an NVIDIA RTX 2080 SUPER, built from the extracted folders. The `.nup` route there is still to be tried. Up to v0.3.0 play hitched now and then there (frames of 40 ms and more, on that card and the 780M); fixed in v0.3.1 |
| AMD cards on Windows | ⚠️ One tried, a Radeon 780M (integrated): v0.2.0 draws coloured discs over the picture there. Fixed in v0.3.0, checked on that card in the first stage only |
| Intel cards | ⚠️ Iris Xe on Linux (Mesa) tried. Up to v0.3.1, Kirby and the enemies were drawn as clear shapes there. Fixed in v0.4.1. Integrated ones are slow: 20-28 frames a second reported on an Iris Xe with the handheld profile, 11 on a UHD 620 (23 with **Handheld scene size** 960 x 540, see Resolution below) |
| Slow graphics cards | ⚠️ The game keeps its speed down to 20 frames a second and is in slow motion under that. New in v0.7.0: **Graphics, Frame rate** 30, a steady 30 frames a second at the game's speed, for a card that holds 30 but swings under 60 (checked on an AMD card on Linux). On a card under 30 it is slower than 60: on an Intel UHD 620 the handheld profile runs at the game's speed at 640 x 360 and 960 x 540 (28 and 24 frames a second) and at about half speed at 1280 x 720 (16). Also new in v0.7.0: **Graphics, Keep speed under 20 FPS**, off unless you turn it on, which keeps the game's speed down to 10 frames a second (on that UHD 620, full speed at 1280 x 720 at 14 to 15 frames a second, and at 1920 x 1080 at 11). Not tried against bosses, mouthful forms or timed minigames: see Frame rate below |
| Stereoscopic 3D | ⚠️ New: **Graphics, Stereoscopic 3D**, two camera views of each frame, shown side by side, over-under, or woven for a LeiaSR display (Acer SpatialLabs, Samsung Odyssey 3D). Side by side and over-under checked headless on an NVIDIA RTX 5090 on Windows, in the first stage (both eyes' lighting and shadows right, the depth the right way round). LeiaSR: the weaver starts and its picture is shown on a PC with SpatialLabs installed; the 3D effect itself not yet looked at by a viewer in front of the display. See Stereoscopic 3D below |
| Cards without mesh shaders (such as NVIDIA GTX 10 and AMD RX 5000) | ⚠️ Should run through a slower compute path (upstream's). Not tried with this game |

## Install and play

### [Download for Windows](https://github.com/mario-ttide/Inhale/releases/latest/download/Inhale-Setup-x64.exe)

### [Download for Linux (AppImage)](https://github.com/mario-ttide/Inhale/releases/latest/download/Inhale-x86_64.AppImage)

Older versions and the `nightly` build of the newest code are on the [Releases](https://github.com/mario-ttide/Inhale/releases) page.
Each download brings its own compiler and every other tool it needs, works without an internet connection, and holds
nothing of the game. `Inhale-Windows-x64.zip` on the same page is the installer's folder unpacked, without an
installer: unzip it anywhere and start `Inhale.exe --profile %APPDATA%\Inhale`, as the installer's shortcuts do. The
page also has the builder on its own, `inhale-builder-<version>-linux-x64` and `inhale-builder-<version>-windows-x64.exe`: one
file that builds and plays from the command line (`inhale-builder build --game <your .nup> --profile <folder>`, then
`inhale-builder --profile <folder>`). On a desktop it shows windows of its own, from a terminal too: opened with
nothing, a setup that finds your copy and builds it, and a build's progress; `--output text` keeps it in the terminal.

### With RecompLauncher

[RecompLauncher](https://recomplauncher.com) installs `inhale-builder-<version>-<system>-recomplauncher.zip`: the
builder as `Inhale.exe` (or `Inhale`) and its `recomplauncher.json`. The launcher asks for your `.nup` or
folder, and the builder builds the game into the install folder's `builds\default` and starts it, with a few of the
menu's settings on the launcher's page. Your saves and settings are in the launcher's profile, `Inhale` in its config
folder; saves from v0.8 and before are copied there at the first start (they stay where they were too). Each update
builds the game again from your copy, and so does a start after your copy changed. Use RecompLauncher 0.90 Beta 68 or
newer. The launcher's **Logs** button opens the game's log folder. Inhale is in RecompLauncher's catalog:
[recomplauncher.com/game/inhale](https://recomplauncher.com/game/inhale).

### On Windows

1. Run `Inhale-Setup-x64.exe`. It installs for you only (no administrator rights) and adds **Inhale Builder** to the
   Start menu and the desktop. The files are not signed yet, so SmartScreen says "Windows protected your PC": choose
   **More info**, then **Run anyway**. To check the file first, compare `Get-FileHash Inhale-Setup-x64.exe` (in
   PowerShell) with the release's `SHA256SUMS`.
2. Start **Inhale Builder**. The first time, it asks for your game and builds it (below).

### On Linux

1. Let the AppImage run as a program: in your file manager, open its **Properties** and turn on "Allow executing
   file as program" (the wording differs between desktops), or run `chmod +x Inhale-x86_64.AppImage`.
2. Double-click it. The first time, it asks for your game and builds it (below). If nothing happens, your system may
   lack FUSE 2 (`libfuse2`): start it from a terminal as `./Inhale-x86_64.AppImage --appimage-extract-and-run`.

**Faster GPU memory on AMD and Intel (`/dev/udmabuf`).** The game is fastest with access to the kernel's `udmabuf`
device; without it, it warns at start and can be much slower on AMD. Check with `ls -l /dev/udmabuf` (if it is
missing: `sudo modprobe udmabuf`). On a desktop, give it to the logged-in user with a file
`/etc/udev/rules.d/70-inhale-udmabuf.rules` that holds `SUBSYSTEM=="misc", KERNEL=="udmabuf", TAG+="uaccess"`, then
run `sudo udevadm control --reload-rules` and `sudo udevadm trigger --action=add /sys/class/misc/udmabuf`. Never run
the game as root. On NVIDIA's own driver the warning can be ignored.

### Build the game

The first start opens the builder's setup window:

1. **Your copy of the game:** it lists the copies it finds (in your Downloads, Desktop, Documents and home folders and
   on your drives). Pick yours, or use **Choose file** for your `.nup` or **Choose folder** for a folder that holds the
   extracted `exefs/` and `aoc/` folders. It is checked to be the right game and version.
2. **Build Inhale:** the whole game is compiled on your PC, which takes a few minutes on a desktop with 12 to 16 cores
   and longer on a smaller one; the window shows the time left. You can stop it: what was compiled is kept for next time.
   The game goes into `builds/default` beside the builder (on Windows the install folder,
   `%LOCALAPPDATA%\Programs\Inhale`; on Linux `~/.local/share/inhale/Inhale`, where the AppImage copies its builder
   once per version), about 12 GB. The build's own files are kept in your cache folder (`~/.cache/inhale/inhale-builder` on
   Linux, `%LOCALAPPDATA%\Inhale\cache\inhale-builder` on Windows) for a quicker next build. There is no folder to choose any more.
3. **Play:** the game starts when the build is done. Every later start (the Start menu or desktop shortcut on
   Windows, the AppImage on Linux) checks first that the game is up to date with your copy and this version, and
   builds it again when it is not, showing its progress. Once the game is built, your .nup can be moved or deleted:
   Inhale asks for it again only when a new version builds the game again. Up to v0.9.1 a game built from a .nup did
   not start without it (issue #70).

Your saves and settings are in the profile, the same one RecompLauncher uses: `%APPDATA%\Inhale` on Windows,
`~/.config/Inhale` on Linux (`saves/`, and `settings/settings.toml`, which the game makes once from an older
`settings.ini` there, keeping your choices). The first start copies your saves there from where v0.8 and
before kept them: on Linux `~/.local/share/inhale`, on Windows the game folder Inhale Builder built into when it was
`%USERPROFILE%\Games\Inhale` (the default). They stay in the old place too. If you chose another folder then, copy its
`user\save` folder into `%APPDATA%\Inhale\saves` before the first start. Once the new game has your saves, the old
game folder can be deleted.

On Linux the AppImage takes `--cli <arguments>` (the builder itself, such as `--cli check --game <your .nup>`).
The window that earlier versions opened first (Inhale Builder's own, made in Python) is gone: the builder's windows do
its work. A game shortcut it made keeps working.

**The first start takes longer.** Before the title screen it prepares the game's shaders and pipelines (about half a
minute on a 12-core PC), so play does not stutter while they compile. Later starts reuse them. A new version of Inhale
can prepare them again once, and so can a start after the shaders kept were lost (a laptop's other GPU, a start closed
while it prepared).

The **Insert** key opens Inhale's own menu in the game (graphics, frame generation, controls). **Graphics, Detail,
Depth of field** turns the game's depth of field off or on at once. **Graphics, Detail, Shadow resolution** sets the
size of the game's shadow map, after a restart: **Game's** is the console's 1400 pixels a side (about 12 MB of video
memory), **High** 2800 (about 47 MB), **Highest** 4096 (about 101 MB). **Auto**, the default, picks it from the
graphics card's memory: the game's size on 4 and 6 GB, High on 8 GB, Highest on 12 GB or more. The game softens its
shadows' edges, so the gain is small: edges a little tighter. On an RX 7900 XTX at 3840 x 2160, Highest costs about
0.5 ms of GPU time a frame over the game's size. The handheld profile keeps the game's own size.

The menu hides the rows made for Longshot's game, which would change nothing in this one (the microphone rows, Sprint,
Camera speed, the Debug tab's cheats, the ocarina's notes, Render resolution, the Upscaler, the Game frame rate cap, the
aiming rows, Mouse turns items, Anti-aliasing and ray tracing, among others), as v0.8 did. Its power menu has Restart
and Quit but not Save, which asks Longshot's game to save: this game saves on its own, as on the console. Longshot's
built-in mods for its game alone (Field of view, Damage taken, Skip title, Grass, Area names, the controller speaker's
sounds) are listed in the Mods tab as not available for your game version.
Walk mode and Walk speed work as before.

**Stereoscopic 3D.** **Graphics, Stereoscopic 3D** draws every frame from two cameras, one for each eye, and shows
them as the mode says: **Side by side** (each eye at half the width: 3D TVs, projectors, headsets, cross- or
parallel-viewing), **Over-under** (each eye at half the height), or **LeiaSR**, which weaves the two eyes for a
light-field display such as Acer SpatialLabs or Samsung Odyssey 3D through the display's own runtime (install the
display's software; the game is then played in a window or full screen on that display, where the runtime follows your
eyes). The lighting, the shadows, the fog and the depth of field are computed for each eye; the HUD and the pause menu are at the screen's
depth. **3D depth** is how far apart far things are in the two pictures (2% of the width by default), **3D
convergence** the distance from the camera that lies at the screen (nearer comes out of it), and **Swap eyes** swaps the
pictures of side by side and over-under. Each frame is drawn twice, so the graphics card does about twice the work (an
RTX 5090 at 2560 x 1440: 60 frames a second without, about 51 with). Leave frame generation and HDR off with LeiaSR.
The environment variables `INHALE_STEREO` (`sbs`, `ou` or `leia`), `INHALE_STEREO_DEPTH` and
`INHALE_STEREO_CONVERGENCE` (in tenths, as the rows) set them over the menu; `INHALE_LEIASR_PATH` names the LeiaSR
runtime's folder when it is not where the display's software puts it. The row's line says what LeiaSR is doing
(running, the service not running, the runtime not found).

**Local co-op.** Every controller plays as the first player unless **Controls, One controller per player** is on. With
it on, each controller is a player of its own, in the order the controllers were connected, and the game's Play Co-op
counts them: the first controller is the first player, with the keyboard and mouse, the second controller the second
player, and so on. A controller unplugged moves the players after it up one. Vibration goes to each player's own
controller, on every kind of controller (HD rumble, a DualSense's haptics, an Xbox controller's triggers). The haptics
play on one DualSense on a cable and one over Bluetooth: a second DualSense on the same link rumbles with its motors.
Motion controls follow the controller used last. Xbox controllers read through XInput, when SDL is missing, all stay the first player's.

**Ultrawide and other shapes.** On a 21:9 or 32:9 screen the game shows more of the world at the sides, as tall as
on a 16:9 screen, and the enemies there move as smoothly as in the middle. The HUD, the menus and the hint
videos keep their 16:9 shape in the middle of the screen, and so do the full-screen movies, with black beside them; the
pause menu's blurred background and a cutscene's black bars cover the whole width, and so do the star wipe between
screens and the loading screen, their star and title in the middle (beside the stage panel's picture its edge is drawn
out to the screen's). A 16:10 or 4:3 screen shows less at
the sides. There the HUD and menus keep their 16:9 shape at the screen's whole width, so they sit a little in from
the top and bottom (5% of the height at 16:10, 12.5% at 4:3), and the full-screen movies have black above and below;
the pause menu's blurred background, a cutscene's black bars, the star wipe and the loading screen reach the top and
bottom. Up to v0.6.0 the HUD and menus were drawn too high there (by 11% at 16:10: an oval coin), and up to v0.5.1
their right tenth was cut at 16:10 (the coin counter, the edge of the pause menu). Up to v0.7.0 the 2D effects of the
HUD and menus were not narrowed with them (on a 32:9 screen the title's sparkles and a deleted file's explosion were
twice as wide and spread over the whole width), and what the game clips to a frame was cut in the wrong place (the
ribbon on a file's card, a world's name on the map, the portrait in a dialog). Up to v0.7.0 a figure's card in the
collection had two dark lines above it and two below on a 16:10 or 4:3 screen. There the 3D figure on its card is
still drawn a little larger than on a 16:9 screen (11% at 16:10).
**Graphics, Aspect ratio** chooses the shape, after a restart: your monitor's own (the default), the game's 16:9 (with
bars at the sides), or another your screen has. **Output resolution** then lists that shape's sizes, such as
3440 x 1440 or 5120 x 1440; at 32:9 it lists 7680 x 2160 too, a 32:9 screen at 4K, and at 16:9 6144 x 3456 (6K) and
7680 x 4320 (8K). The 3D scene is drawn at those sizes too. The environment variable `HOS_ASPECT` sets a ratio, such as `HOS_ASPECT=2.3889`.

**Resolution.** The picture is drawn at the Output resolution: the game's HUD, menus and text, and its 3D scene drawn
into them, are drawn at the output's own pixels, not at the game's 2560 x 1440 stretched to the screen as up to this
version (at 7680 x 2160 that was three screen columns to each of the picture's). The 3D scene is drawn at your screen's size up to 7680 x 4320 (a 16:9 screen wider than 2560 x 1440),
and at 2560 x 1440 on any other 16:9 screen. On a screen of another shape it takes that shape, at least 1440 lines high
and 2560 wide, and up to the pixels of 7680 x 4320: 3440 x 1440 on a 3440 x 1440 screen, 5120 x 1440 on a 5120 x 1440
one, 5120 x 2160 on a 5120 x 2160 one, 7680 x 2160 on a 7680 x 2160 one, 2560 x 1600 on a 1920 x 1200 one. Above 2560 x 1440
the game's memory for its render targets is made larger to hold the scene with room to spare, by how much RAM your PC
has: the game's own margin with 48 GB or more, less with 24 GB or less (on a 96 GB PC 2.3 GB at 4K, 3.4 GB at 5120 x
2880, 4.4 GB at 6K, 6.3 GB at 8K; the game's own is 1.5 GB). The game is also told of that much more
memory, and with 24 GB of RAM or more of 1 to 4 GB to spare. These are set as the game starts: a change of the Output
resolution takes effect after a restart. `HOS_RT_POOL_MB=<MB>` (64 to 16384) sets the render targets' memory by hand,
`HOS_MEMORY_MB=<MB>` the game's memory in all. The
game's dynamic resolution is off, so the size stays fixed; turn **Graphics, Dynamic resolution** on (docked profile,
after a restart) to let the game lower it under load. The handheld profile draws the scene at the game's handheld size, 1920 x 1080, and does
not lower it under your PC's load. On a slow graphics card, such as a laptop's integrated one, choose a smaller
**Graphics, Handheld scene size** with the handheld profile on (after a restart): at 1280 x 720 the scene is drawn at
that size and stretched to the screen (on an integrated Radeon 610M 1280 x 720 gave 56 frames a second where
1920 x 1080 gave 33, and on an Intel UHD 620 960 x 540 gave 23 where 1920 x 1080 gave 11). The environment variable
`HOS_SCENE_HEIGHT` sets any height from 360 to 1080 instead, such as `HOS_SCENE_HEIGHT=720`. Up to v0.5.1 the handheld profile could show a dark,
enlarged corner of the scene for some seconds on a card without the game's upscaler (AMD and Intel integrated ones);
fixed since.

**Frame rate.** The game runs at 60 frames a second. On a slower PC it keeps its own speed down to 20 frames a
second, and under that it goes into slow motion. Where a graphics card holds 30 but swings under 60, set **Graphics,
Frame rate** to 30 (new in v0.7.0): the game then draws a steady 30 frames a second at the same game speed. It applies
at once; the opening movie and the loading screens stay at 60. The environment variable `HOS_KIRBY_FPS=30` (or `60`)
chooses for that run and locks the row. On a card that stays under 30, leave it at 60: 30 is slower there (an Intel
UHD 620 at 960 x 540 gave 24 frames a second at the game's speed at 60, and 20 at three quarters of the speed at 30).
Choose a smaller scene for such a card instead (Resolution, above).

Where a card stays under 20 frames a second all the same, **Graphics, Keep speed under 20 FPS** (new in v0.7.0, off
unless you turn it on) takes the slow motion away: the game keeps its own speed down to 10 frames a second. It does
not add frames: on an Intel UHD 620 at 1280 x 720 the game ran at about 16 frames a second at a little over half its
speed, and runs at about 15 at its full speed with the row on. With it on, Frame rate 30 no longer slows the game
under 30 either. It applies at once; `HOS_KIRBY_KEEP_SPEED=1` (or `0`) chooses for that run and locks the row.
The game then moves further in one frame than its makers allowed for, and that was tried in two short walks only: if
Kirby or an enemy passes through a wall or a floor, or a timer runs wrong, turn the row off and report it.

**Distant animation.** The game animates far objects and enemies less often than near ones: past a middle distance at
half the frame rate, further at a quarter, and the farthest stand still. Inhale has played the first two at the full
frame rate since its first version. **Graphics, Distant animation** (new after v0.8.2) chooses: **Middle distance**,
the default, as before; **All distances**, which also animates the farthest objects in view (as the 60 fps "Full"
patch for the console does); or **The game's**. Objects outside the view keep the game's slower updates at every
choice. It applies at once; `HOS_KIRBY_FAR=0`, `1` or `2` (in that order) chooses for that run and locks the row. On
the first stage's walk the three choices cost the same processor time within what varies from run to run.

**Draw distance.** In its large areas (the world map, the Arena, the wide parts of some stages) the game fades out and
stops drawing enemies, items and placed scenery past a set distance, and six Star-Crossed World stages also cut off
far land; so things pop in at the edge of a wide view. **Graphics, Draw distance** (new after v0.8.2) multiplies those
distances by **2x**, **4x** or **8x**; **The game's** is the default. Most stages draw everything already and look the
same at every choice. It applies when the next area loads; `HOS_KIRBY_LOD=0` to `3` (in that order) chooses for that
run and locks the row. The changed stage files are written to `cache/lod` in the game folder.

**Full detail models.** Far away, the game draws most of its models (plants, trees, rocks, enemies) with a coarser copy
of about half their triangles, so a model changes shape as you come near it. **Graphics, Full detail models** (off
unless you turn it on) draws every model at full detail at any distance. The difference is small: the coarse copies
were made to look alike from afar. In a walk on the first stage the game used them for 130 to 380 draws a frame. It
applies at once; `HOS_KIRBY_LOD_MODEL=1` (or `0`) chooses for that run and locks the row.

**Expanded pipeline guesser.** The shader step at each start builds the pipelines your play has needed before, so a
place you have been does not stutter again; the first visit to a new place can still stop briefly while its pipelines
are made. **Graphics, Expanded pipeline guesser** (new after v0.8.2, off by default) has the next start's shader step
also build, once, the many more pipelines Inhale predicts from the ones you have played (about 90,000 on this game),
for the graphics driver's own cache. That step then takes substantially longer: about 3 minutes on an RTX 5090, much
longer on a slower PC. It should reduce stutters, but it will not eliminate them: of the 249 pipelines one 14-minute
session made in play, 84 were new to the driver and of shaders the step had prepared, and it would have covered 67 of
them; it can do nothing for the 81 of shaders first met in play. Those it covers still load from the driver's cache
when first drawn. The driver must keep them, about 1 GB of its cache with the pipelines of your play: NVIDIA's shader
cache size (in its control panel) may need raising. It runs once while the row stays on; turning the row off and on
again runs it again, and so does an update that changes how it guesses. `RX_VK_COMPILE_SHADERS=all` or `most` (or a build made with **Compile shaders: All**) decides
instead and locks the row.

**If the picture goes wrong where an older version drew it right**, set **Debug, Graphics queue order** to Arrival
(after a restart) and report what you see. It hands the game's graphics work to your PC in the order of v0.2.0
and before, in which the crystal covering of the Star-Crossed World stages vanishes for single frames.

**Sound on 5.1.** With **Audio, Speaker layout** on 5.1 (or on Auto with 5.1 speakers, or `HOS_AUDIO_CHANNELS=6`)
the game plays its own surround mix: its sound engine mixes in surround, and sounds behind the camera, ambience and
reverb come from the rear pair. The game folded that mix down to stereo itself; it no longer does with 5.1 speakers.
The game itself never used the centre or the LFE, and now uses both. A sound is panned over the three front speakers:
Kirby's own sounds, the menus' and anything straight ahead come from the centre speaker. The music and the
ambience stay on the left and right. Sound effects also send their bass (below 120 Hz) to the LFE. The game's
effects (its reverb) keep their own mix. `HOS_KIRBY_CENTRE=0`..`100` (100 unless set) sets how far the front goes onto
the centre speaker (0: the game's left and right only); `HOS_KIRBY_LFE=0`..`100` (50 unless set) is the LFE send (0:
none). Up to v0.8.2 5.1 played stereo (from v0.7.0, for Windows or a receiver to spread) or, before that, the stereo
on the front pair alone. **Audio, Centre in front speakers** (and `HOS_AUDIO_CENTRE`) also plays the centre from the
front pair. On real 5.1 speakers, turn it off: on, the sounds in the middle come from all three front speakers and
are 3 dB louder.

Each of these four rows has an environment variable too, which wins over the row for that run and locks it:
`HOS_DYNAMIC_RES=1`, `HOS_SCENE_HEIGHT=<lines>`, `HOS_KIRBY_QUEUE_ORDER=0`, `HOS_AUDIO_CENTRE=0`. Up to v0.5.1 three
of them were environment variables only, with no row.

**Typing a text the game asks for.** At the post office in Waddle Dee Town, **Present Code** asks for a code. Inhale
draws a keyboard of its own over the picture and the PC's keyboard types into it: Enter accepts the text, Escape leaves
without one. Only printable ASCII characters get in, as the menu's letters are the ones it draws. Only a keyboard
types, but a controller accepts and leaves it with the buttons the game's A and B are on, so a player with no keyboard
is never stuck on it (the game stays where it was until the text is in or the keyboard is left; minimizing the window
keeps it). Up to v0.7.0 the game's request was answered with an empty text at once, so it said the code had been
cancelled (issue #30). The environment variable `HOS_SWKBD=<text>` answers every request with that text, typed by
nobody (its printable ASCII characters alone): for a scripted or headless run, or a PC with no keyboard.

### Reporting a problem

Attach the game's log, `logs/inhale_log.txt` in the game folder, `builds/default` (in RecompLauncher: the **Logs**
button). A build that failed writes `logs/inhale_update.log` there. Each start
keeps the four runs before as `inhale_log.1.txt` (the last) to `inhale_log.4.txt`: if you started the game again after
a crash, the crash is in `inhale_log.1.txt`. Up to v0.5.0, a start from RecompLauncher wrote no log there, so the file
in that folder was an old one.

## What you need

**Your copy of the game:** *Kirby and the Forgotten Land, Nintendo Switch 2 Edition + Star-Crossed World*, as one
`.nup` file, or as the extracted folders: `exefs/` (program `04004d300c5ae001`, v65536) and `aoc/<title id>/romfs/`
(the data, `01004d300c5af001`). The builder checks the version; other versions are not supported.

| Component | What you need |
|---|---|
| **Operating system** | 64-bit Windows 10 or 11 (tested on 11), or 64-bit Linux with glibc 2.35 or newer (Ubuntu 22.04 and later, Fedora, Arch, SteamOS) |
| **Graphics card** | Vulkan 1.3 with an up-to-date driver (on Linux: Mesa or NVIDIA's own). Mesh shaders are not needed |
| **Storage** | About 12 GB for the game folder, plus room for the build's own files |
| **Internet** | Not needed: the download brings everything |

No minimum processor or memory has been measured yet. Tested on a 12-core Ryzen 9 7900X with 64 GB, and on a 16-core
Windows PC with 26 GB.

## Build from source

For development, or to build without the packages. The builder is `inhale-builder`, a Rust program in `builder/`
(upstream's, with this game's steps beside it): it reads the game, translates its code to C, compiles it with the
runtime and makes the game folder. Python is only for the checks and the development scripts.

### What you need to build

- Linux, x86-64. (Windows: use the installer; building from a checkout there is Longshot's route, less tried.)
- Rust 1.99.1 (`tool rust` in `tools.lock`, as CI reads it), clang and lld, pkg-config, git, and Python 3.12
  or newer for the checks.
- FFmpeg's development files (libavcodec, libavutil, libswscale, libswresample) and dav1d's.
- The Vulkan, SPIR-V and Vulkan Memory Allocator headers. Distributions ship the first two; VMA is often not packaged:
  put `include/vk_mem_alloc.h` of [VMA](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) (3.1 or
  newer) in `/usr/local/include`, or point `INHALE_VMA_HEADERS` at its folder. When a distribution's Vulkan or SPIR-V
  headers are too old, set `INHALE_VULKAN_HEADERS` and `INHALE_SPIRV_HEADERS` to newer ones (the commits the checks
  use are in `.github/workflows/ci.yml`).
- To play: a GPU and driver with Vulkan 1.3 (mesh shaders not needed), the Vulkan loader, and SDL 3 (or SDL 2),
  which the game loads at run time.
- For the checks: spirv-tools (`spirv-val`) and glslang 16.6.0.
- About 12 GB of disk for the extracted game data, plus the build's own files.

On Arch Linux (as tested):

```
pacman -S --needed rustup clang lld pkgconf python git ffmpeg dav1d vulkan-headers spirv-headers \
    vulkan-icd-loader sdl3 spirv-tools glslang
rustup toolchain install 1.99.1 && rustup default 1.99.1
```

### One command: build and play

```
cargo build --release --locked -p inhale-builder
./target/release/inhale-builder build --game /path/to/your/package.nup --profile ~/.config/Inhale
./target/release/inhale-builder --profile ~/.config/Inhale
```

`--game` takes the .nup, or a dump folder with `exefs/` and `aoc/<title id>/romfs` (the game's files are a data title
of their own). `build` makes the game in `builds/default` beside the program (`target/release/builds/default` here)
from the checkout's sources, with its work folder and caches in `~/.cache/inhale-builder` (or
`~/.cache/inhale/inhale-builder` on a new PC); the profile holds the saves and the settings, and
`~/.config/Inhale` is the one Inhale Builder and RecompLauncher use. The second line plays it, and builds it again
first when the checkout or your copy changed. The builder translates and compiles the code, draws the other
controllers' button icons, lists the game's shaders and places the game's data beside the program; what did not
change is kept.

`./target/release/inhale-builder dev build --game <...> --out <folder>` makes a game folder anywhere instead, with no
profile (its work folder and caches in `~/.cache/inhale-builder` unless `--work` and `--store` say otherwise): start
`<folder>/inhale` and its saves go to `$XDG_DATA_HOME/inhale`. The Insert key opens the port's own menu.
`inhale-builder --help` lists the other commands.

### Check the tools

```
python -I -B tests/run_all.py              # the game-free checks
python -I scripts/check_third_party.py     # third_party/ is unmodified
cargo test --workspace --locked            # the builder's own tests
./target/release/inhale-builder check --game /path/to/your/package.nup   # is this the game and the build it needs
```

`inhale-builder dev image`, `dev lift`, `dev compile` and the other `dev` commands run the build's steps one at a time
for development (`dev sites` places the hook sites of `game/sites/` in an image and says where each one is).
`docs/design.md` says how far each gets today and which switches help when one stops.

### Following Longshot

`scripts/sync_upstream.py` applies Longshot's changes since the commit recorded in `PROVENANCE.md`. It puts both
sides of Longshot's diff through the rule of `scripts/rename_full.py` first, so the changes arrive under this fork's
names; run `scripts/rename_full.py` after a sync to see that nothing is left to rename.

`scripts/sync_nightly.py` does a sync with nobody at the keyboard, for a timer to run each night: it fetches
Longshot, has Claude Code do the sync in a clone under `work/sync/`, and moves `main` and pushes it only when the
checks pass and, where the game's files are at hand, the game still starts. Its docstring has the order and what a
stopped night leaves.

## How it works

Python tools translate the game's AArch64 code to C, clang compiles that C, a native runtime written in C stands in
for the console's system and its NVN2 graphics API, and a Vulkan back end replays the graphics calls. There is no CPU
or GPU emulation. The stages of the work and what each has reached are in [docs/design.md](docs/design.md).

Inhale is a fork of [Longshot](https://git.magicbean.dev/MagicBeanDev/Longshot), which does the same for another game
(`PROVENANCE.md`, `CREDITS.md`). Most of the code is still Longshot's; its name was changed through the tree by a
script (`scripts/rename_full.py`).

## Licence

GPL-3.0-or-later (`LICENSE`). Copyright lines, the notice of modification and the people whose work this is:
`CREDITS.md`.

Inhale is an unofficial fan project, not affiliated with or endorsed by Nintendo or HAL Laboratory.
