# R2SEGA8

<img src="assets/r2sega8.png" alt="R2SEGA8 logo" width="160">

Play **SG-1000**, **Master System** and **Game Gear** games on Windows or Linux with a keyboard or gamepad.

[**Download R2SEGA8**](https://github.com/jpaulobf/R2SEGA8/releases) · [Game compatibility](COMPATIBILITY_LIST.md) · [What's new](CHANGELOG.md)

## Play your first game

1. Download the package for your system, extract it and start **R2SEGA8**.
2. Press **Ctrl+O** and choose your game file (ROM) or drag it into the window.
3. Move with **WASD** and use **J** and **K** for buttons 1 and 2. On Game Gear, press **Enter** to start.

Use `.sg` for SG-1000, `.sms` for Master System and `.gg` for Game Gear. You can also open a game directly from a ZIP file.

## Default controls

| Action | Player 1 | Player 2 |
| --- | --- | --- |
| Move | W A S D | Arrow keys |
| Button 1 / 2 | J / K | Z / X |
| Turbo 1 / 2 | U / I | C / V |
| Pause / Hold (SG-1000 and Master System) | Enter | 1 |

To use a gamepad, open **Options > Input > Player Controller**, select your player and choose **Joystick**.
To change the keys, open **Options > Input > Configure Keyboard**.

For Master System light-gun games, turn on **Options > Input > Enable Light Phaser**. Aim with the mouse and left-click to fire.

## Save and resume

Press **F5** to save and **F6** to pick up where you left off.
Each game has three slots. Choose one under **File > Save State Slot** before saving or loading.

Want to resume automatically? Turn on **File > Auto-load Last Save-State (Current Game)**.
Remember to press **F5** before you quit.

## Handy shortcuts

| Action | Shortcut |
| --- | --- |
| Pause or resume emulation | Pause/Break |
| Toggle fullscreen | Ctrl+F or Alt+Enter |
| Restart the game | F12 |
| Fast-forward | Hold Tab or R2 |
| Rewind | Hold Caps Lock or L2 |

Fast-forward is on by default. Enable rewind in **Options > Hacks**.

## More help

- [Player guide](docs/PlayerGuide.md) covers in-game saves, profiles and display settings.
- [Build and test guide](docs/Building.md) · [Offline ROM tester](docs/RomTester.md) · [All documentation](docs/)

[GPL v3.0](LICENSE)
