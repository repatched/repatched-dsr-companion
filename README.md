# REPATCHED Companion Mod (Dark Souls: Remastered)

Source code for the **REPATCHED Companion Mod** and its standalone launcher for *Dark Souls: Remastered* (v1.03). Built in Python using [Soulstruct](https://github.com/Grimrukh/soulstruct).

> **Offline play only.** Do not take modded files or saves into online multiplayer. Always back up your saves before patching (`Documents\NBGI\DARK SOULS REMASTERED`).

## Features
- **Black Knight / Silver Knight** companion presets
- Customizable **Fighting Style** (e.g., Solaire default)
- Adjustable **Health** (or **Infinite Health**) and **Damage Multiplier** (or **One-shot**)
- **Automatic Warp (Tight Spaces)** when stuck or separated in narrow corridors
- One-click **Patch** and **Restore to Vanilla**
- Built-in **Open Log** and **Report a Bug** buttons

## Running from Source
1. Install Python 3.x.
2. Install dependencies:
   ```bash
   pip install -r requirements.txt
   ```
   *(Main dependency: `soulstruct`)*
3. Run the launcher script:
   ```bash
   python launcher.py
   ```

## Building the Standalone Executable (Windows)
The compiled `Repatched Launcher.exe` distributed on Nexus Mods is packaged from this source using PyInstaller:

```bash
pip install pyinstaller
pyinstaller --onefile --noconsole --name "Repatched Launcher" launcher.py
```

The built executable will appear in the `dist/` folder.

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
