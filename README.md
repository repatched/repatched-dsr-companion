# REPATCHED Companion Mod (Dark Souls: Remastered)

Source code for the **REPATCHED Companion Mod** and its standalone launcher for *Dark Souls: Remastered* (v1.03). The launcher is built in Python using [Soulstruct](https://github.com/Grimrukh/soulstruct), alongside a C++ `dinput8.dll` proxy.

> **Offline play only.** Do not take modded files or saves into online multiplayer. Always back up your saves before patching (`Documents\NBGI\DARK SOULS REMASTERED`).

## Features
- **Black Knight / Silver Knight** companion presets
- Customizable **Fighting Style** (e.g., Solaire default)
- Adjustable **Health** (or **Infinite Health**) and **Damage Multiplier** (or **One-shot**)
- **Automatic Warp (Tight Spaces)** when stuck or separated in narrow corridors
- One-click **Patch** and **Restore to Vanilla**
- Built-in **Open Log** and **Report a Bug** buttons

## Repository Structure
- `repatched_launcher.py` — Standalone GUI launcher for patching and restoring game files
- `repatched_minimal_msb.py` — MSB patching script
- `src/` — C++ source for the `dinput8.dll` proxy (`companion.cpp`, `proxy.cpp`, `log.h`)
- `CMakeLists.txt` & `dinput8.def` — CMake build configuration and DLL export definitions
- `build.bat` — Builds `dinput8.dll`
- `build_exe.bat` — Packages `repatched_launcher.py` into a standalone `.exe`

## Running from Source
1. Install Python 3.x and `soulstruct`:
   ```bash
   pip install soulstruct
   ```
2. Run the launcher script:
   ```bash
   python repatched_launcher.py
   ```

## Building (Windows)

### 1. Build `dinput8.dll`
Run `build.bat` (uses `CMakeLists.txt`, `dinput8.def`, and `src/`).

### 2. Build the Standalone Launcher (`Repatched Launcher.exe`)
Run `build_exe.bat`, which packages `repatched_launcher.py` using PyInstaller. The compiled executable is output to the `dist/` folder.

## Usage
1. Close *Dark Souls: Remastered*.
2. Run `Repatched Launcher.exe`.
3. Click **Browse** and select your `DarkSoulsRemastered.exe`.
4. Choose your companion preset, fighting style, and stats.
5. Click **Patch**, then launch the game in **offline mode**.
6. To uninstall, close the game, open the launcher, and click **Restore to Vanilla**.

## Links & Support
- **Nexus Mods:** https://www.nexusmods.com/darksoulsremastered/mods/1651
- **Discord (Updates & Bug Reports):** https://discord.gg/mXJYxXvara

## Credits
- **Soulstruct** by Grimrukh (Scott Mooney) — https://github.com/Grimrukh/soulstruct
