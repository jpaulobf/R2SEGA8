# R2SEGA8 offline ROM tester

Build the `R2SEGA8-Tester` target with CMake. The tester uses the emulator core directly and also builds with `R2SEGA8_BUILD_GUI=OFF`. It runs without opening a game window or playing audio.

From the project directory, run one of these PowerShell commands.

```powershell
.\bin\R2SEGA8-Tester.exe --console sg1000
.\bin\R2SEGA8-Tester.exe --console sms
.\bin\R2SEGA8-Tester.exe --console sgg
```

Choose exactly one console. The first positional argument also works, for example `R2SEGA8-Tester.exe sms`.

| Console | Argument | Default ROM folder | Extension |
| --- | --- | --- | --- |
| SG-1000 | `sg1000` | `E:\Entretenimento\Emuladores\Roms\SG-1000` | .sg |
| Master System | `sms` | `E:\Entretenimento\Emuladores\Roms\SMS` | .sms |
| Game Gear | `sgg` | `E:\Entretenimento\Emuladores\Roms\SGG` | .gg |

The [console table](../tools/RomTester.cpp) holds the default paths. The tester scans only the selected directory, skips subdirectories and uses the first matching entry in each ZIP. A damaged archive or one without a compatible entry appears as a failure. The selected console determines which board runs the game.

## Short runs and options

```powershell
.\bin\R2SEGA8-Tester.exe --console sms --limit 10 --seconds 30
.\bin\R2SEGA8-Tester.exe --console sgg --filter "Wonder Boy" --strategy observe
.\bin\R2SEGA8-Tester.exe --console sg1000 --rom-dir "D:\Games\SG" --output "D:\Reports\SG"
```

| Option | Default | Behavior |
| --- | --- | --- |
| `--rom-dir` | Console folder | Override the input directory for this run |
| `--output` | `output` under the input directory | Destination for HTML and the `images` subdirectory |
| `--filter` | All files | Match a substring of the outer filename |
| `--limit` | All matches | Take the first N matches in filename order |
| `--seconds` | 90 | Emulate 1 to 600 seconds per file |
| `--jobs` | 3 | Run 1 to 16 games concurrently |
| `--strategy` | `auto` | Choose `auto`, `a`, `b`, `start` or `observe` |

Automatic input presses A and B, then tries moving right and using the action buttons. It uses Start on native Game Gear games. On the SG-1000, Master System and Game Gear in SMS mode, Start triggers Pause, so automatic input avoids it. Use `start` to explicitly exercise that button. Strategies `a` and `b` repeat a single action after startup. Use `observe` to watch a demo without input.

## Reviewing the results

Open the dated HTML file in the selected output directory. Refresh during the run to see completed games. Keep the relative `images` directory when moving a report. Captures are taken after 3, 10, 20, 30, 45, 60 and 90 emulated seconds within the time budget, plus the final second. Timing follows each board's clock and video profile.

Search by filename, select a status, then click a screenshot. Use the arrow keys to browse visible games and Esc to close the enlarged image.

- **Falhas** includes loading, execution and capture errors.
- **Revisar** flags possible stalls, prolonged black or static screens, missing audio and inconclusive control probes. Menus and quiet scenes may trigger these warnings.
- **Sem alertas** means the probes found no warning signs. Check the images to confirm whether the game reached a playable section.

The control probe compares a second of normal input with a second of neutral input from the same emulated state. A visual change can occur in a menu. The tester keeps temporary states in memory and leaves the emulator's saves and compatibility list untouched. A completed batch exits successfully even if individual games failed.
