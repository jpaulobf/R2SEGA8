# R2SEGA8

<div align="center">
  <img src="https://github.com/jpaulobf/R2SEGA8/blob/main/assets/r2sega8.png" height="380"/>
</div>

<br>
A Sega SG-1000, Master System and Game Gear emulator written from
scratch in C++, developed alongside R2NES / R2BOY.

- **SG-1000** emulation is stable for general use.
- **Master System** games have run well in extensive gameplay tests.
  The [compatibility list](COMPATIBILITY_LIST.md) currently covers only a
  small part of that testing.
- **Game Gear** emulation supports stereo PSG audio. See the
  [compatibility list](COMPATIBILITY_LIST.md#jogos---game-gear) for test results and known issues.

## Opening a ROM

Use **File > Open** or **Ctrl+O**, then click a ROM to load it immediately.
Dragging a ROM into the window also loads it directly. ZIP archives are supported:
the first `.sg`, `.sms` or `.gg` entry is loaded, using its extension to select
the system. Stored and DEFLATE entries are supported; ZIP64, encrypted and
multi-disk archives are not supported. ROMs are limited to 16 MiB and ZIPs to
128 MiB.

Use **File > Reset** or **F12** to restart the current ROM, and **File > Unload**
to stop emulation and close the cartridge. Audio preferences stay unchanged.

Press **Pause/Break** to pause or resume. Opening a menu pauses emulation;
closing it resumes only if you did not pause manually.

ROM extensions are case-insensitive. Automatic identification of `.bin` files
is pending.

## Save states

For SG-1000, Master System and Game Gear, use **File > Save State** (**F5**)
and **File > Load State** (**F6**). Select one of three per-ROM slots in
**File > Save State Slot**. Master System states require the same NTSC/PAL
console profile used when saving. Save states require version 5 on Master
System and version 1 on SG-1000. Game Gear uses version 5 for native games,
version 3 for SMS mode and version 6 for 93C46 cartridges. Older Game Gear
states (versions 2 and 4) load with the parallel port reset. Rewind is available
for all three systems.

### Auto-load Last Save-State

Open **File** and look below **Save State Slot**. Both options start off and
are independent of profile Auto-Restore.

- **Auto-load Last Save-State (Global)** resumes every game.
- **Auto-load Last Save-State (Current Game)** resumes only the loaded ROM.
  This option is disabled when no ROM is loaded or Global is on. Turning
  Global off brings back each game's saved choice.

Changes are saved immediately. Per-game preferences survive profile deletion.

When enabled, opening a ROM applies its settings first, then loads the most
recently modified of the three save slots and selects that slot. If the
latest state is missing, invalid or incompatible, the game starts normally. No new
state is created on exit. Reset does not trigger auto-load.

## Profiles

Use **Profiles > Emulator Profile** for one global setup, or **Profiles >
Game Profile** for a setup tied to the current ROM. Each save replaces the
previous snapshot of display, audio, input and hack settings. You can also
save in fullscreen with **Ctrl+Shift+E** (emulator) or **Ctrl+Shift+G** (game).

Both **Auto-Restore** options start off. The emulator profile applies at
startup and a matching game profile applies when opening a ROM. A missing
or invalid game profile leaves the current settings in place. Manual restore
remains available with Auto-Restore enabled. A manual region change that
restarts a Master System game asks for confirmation.

**Restore Factory Defaults** resets the current settings and keeps saved
profiles. **Delete Profile** removes the global snapshot and turns off both
**Auto-Restore Emulator Profile** and global **Auto-load Last Save-State**.
**Delete Game Profile** removes only that game's snapshot.
Both leave the current session unchanged. After global deletion, the next
startup uses the usual defaults. Restoring a profile never writes to
`resources/keyboard.ini`.

Profiles are stored in the SDL preferences folder under `profiles`
(`%APPDATA%\R2SEGA8\R2SEGA8\profiles` on Windows). Game profiles use the
same system ID and ROM hash as saves. Check the console for errors. Saving
again replaces an incompatible or damaged profile. See the
[profile maintenance guide](docs/Profiles.md) for format changes.

## In-game saves

Codemasters cartridges can map 8 KiB of work RAM at $A000–$BFFF.
Save states and rewind preserve this memory. It has no battery and
does not create a `.sav` file.

Master System and Game Gear games using the Sega mapper can save progress
directly to cartridge SRAM. R2SEGA8 checks for changes every five seconds
and writes pending changes on reset, ROM switch, unload and normal exit.
Reset and PAL/NTSC changes preserve SRAM.

The Majors - Pro Baseball (USA) uses a 128-byte 93C46 EEPROM. R2SEGA8
saves it in a separate `.eep` file and leaves any older `.sav` file intact.

Sega SRAM saves are raw 32 KiB `.sav` files. Both formats use the save state folder
(`%APPDATA%\R2SEGA8\R2SEGA8\saves` on Windows). The filename combines the
system ID and ROM content hash, so renaming a ROM or opening it from a ZIP
keeps the same save. Back up this folder before moving to another computer.

Loading a state or rewinding restores cartridge RAM in memory. The disk
save changes only when the game writes different data to SRAM again.
If a save has an unexpected size, loading stops to protect the file.

## Display

Starts at **3X**. Choose **1X–5X** in **Display**, or press **Ctrl+1–5**.
**Display > Integer Scaling** is enabled by default. It keeps each game pixel
the same size when the window is maximized or in aspect-ratio fullscreen.
Turn it off to fill more of the available area with fractional scaling.
**Fullscreen Stretched** always fills the screen.
Maximizing is allowed. Manual resizing is blocked.

Master System and Game Gear games in Mode 4 support two optional effects.
Both start off and can be saved together or separately in either profile.

- **Display > Smooth Dithering** averages alternating background colors in
  checkerboards made of single pixels or horizontal pairs.
- **Display > Enable Transparency** blends a checkerboard sprite with the
  background behind it, or a priority tile with a sprite underneath.

Try each effect separately before combining them. Some intentional textures
also form checkerboards. Changing these filters clears the rewind history.

**Display > Render** switches between Software, DirectX 11, OpenGL and Vulkan
without restarting the game. Available choices depend on SDL and your hardware.
Manual selections are saved in `resources/renderer.ini`. Emulator and game
profiles can override the renderer for the session. If a driver fails to start,
R2SEGA8 falls back to Software.

**Display > Render with GPU** is off by default. On Windows with Direct3D 12,
it enables GPU video composition for SG-1000, Master System and Game Gear.
**Display > Render** is disabled while GPU composition is active. Turning
GPU composition off restores the previous renderer and re-enables the menu.
Scanlines and left cropping work on the GPU for all three systems. Master System
and Game Gear also support Smooth Dithering and Enable Transparency in Mode 4.
All five built-in [shader presets](docs/SHADERS.md) run directly on the GPU
without transferring the image back to the CPU. Emulator and game profiles
store this option. Only version 4 profiles are loaded. Save states are unaffected.

**Display > Console Region** selects Auto, NTSC or PAL for Master System. Auto
uses PAL for ROM filenames tagged Europe or Australia and NTSC otherwise.
Changing the profile restarts the loaded Master System game. PAL runs at about
49.70 Hz. **Display > VSync** is enabled by default and synchronizes presentation
with the monitor. Emulation runs at the console's native rate in either mode.
Hold **Tab** for silent fast-forward. **Hacks > Enable Fast-Forward** starts enabled.
The title shows emulated FPS before the ROM filename.

## Controls

Use **WASD or arrow keys** to move, **K** for button **1**, **J** for button **2**,
and **Enter** for SG-1000 Pause/Hold or Game Gear Start. **I/U** provide turbo for buttons **1/2**.

SDL-compatible gamepads are detected automatically, including connection and
removal while running. Two players are supported. See the [input guide](docs/Input.md)
for gamepad positions and keyboard mappings.

For Master System light-gun games, choose **Input > Enable Light Phaser**.
Aim with the mouse and press the left mouse button to fire. The Light Phaser
occupies controller port 1 while enabled.

## Building

Requires **CMake 3.16+**, a **C++17 compiler** and **Git**. The first build
needs internet access to download dependencies.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug --parallel
ctest --test-dir build -C Debug --output-on-failure
```

The application is generated in `bin/` (or `bin/Debug/`). See the
[build guide](docs/Building.md) for platform notes and builds without a GUI.

## Documentation

- [Offline ROM tester](docs/RomTester.md)
- [Architecture and development roadmap](docs/Architecture.md)
- [Z80 implementation and validation](docs/Z80.md)
- [Initial TMS9918 video and demo ROM](docs/TMS9918.md)
- [SN76489AN audio](docs/SN76489.md)
- [Display options](docs/Display.md)
- [Changelog](CHANGELOG.md)

## License

Released under the GNU General Public License v3.0. See [LICENSE](LICENSE).
