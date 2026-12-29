# Destruction Derby (PC, Windows 95 S3D version) – modern PC fix

An installer that makes the **Windows 95 S3D version of Destruction Derby** (Psygnosis, 1995) run on modern Windows with any graphics card. This version came bundled with **Diamond Stealth 3D 2000** (S3 ViRGE) graphics cards and normally needs that card and its drivers.

| What you get | |
|---|---|
| **Runs without an S3 card** | The S3 ViRGE renderer (`AYAPI.DLL`) is replaced by one that draws with Direct3D 9. No S3 drivers, no `s3dtkw.dll`, no Diamond card check. |
| **High resolution** | Draws at your screen's resolution, with optional supersampling (anti-aliasing). |
| **Smooth textures** | Bilinear texture filtering, with clean edges on see-through texels. Can be turned off for the original sharp pixels. |
| **Widescreen races** | Races fill a widescreen monitor with a wider view (more on the sides, nothing stretched). The HUD stays in proportion. Menus stay 4:3. |
| **Smooth road and grass** | The game's 320 x 200 software road is redrawn on the GPU at full resolution, with mipmaps and anisotropic filtering. |
| **Steady scenery** | Walls, buildings and cars are drawn at exact positions with proper perspective, so they no longer wobble and their textures no longer bend. Distant textures shimmer less. |
| **Sharper menus** | Redrawn lettering and sharpened pictures on the menu pages, made from your own game's pictures plus a file of differences. |
| **Full-detail cars** | Cars always use their full-detail models instead of switching to low-detail ones at a distance. |
| **No CD needed** | The CD check is answered by the patch. CD music plays from audio files, if you add them (see below). |
| **Crash fix** | Fixes the crash on leaving the attract demo on Windows NT/10/11 (a Windows 95-only instruction). |

## Requirements

- The Windows 95 S3D version of Destruction Derby, copied to your hard drive (the folder with `DD.EXE` **and** `AYAPI.DLL`). The DOS version won't work with this.
- Windows 7 or later, any DirectX 9 capable graphics card.

It was made and tested with a `DD.EXE` of 467,456 bytes (MD5 `D060A0DD240AFA8F70A0A7656A43B16D`) and its S3 `AYAPI.DLL` of 144,080 bytes (MD5 `C21A4F966928B7805F1718466DBAB337`). The installer tells you if yours is different.

## Install

1. Close Destruction Derby.
2. Run `DestructionDerbyFixSetup.exe`. If it's in the game folder or a usual install location, it finds the game by itself; otherwise press **Browse...** and pick the folder with `DD.EXE`.
3. Press **Install**.
4. Start `DD.EXE` as usual.

What it changes: the game's `AYAPI.DLL` is renamed to `AYAPI_S3.DLL` and the new `AYAPI.DLL` takes its place. `hdmenus.pak` (menu pictures), `ayapi.ini` (settings) and an empty `MUSIC` folder are added. `DD.EXE` isn't changed, and nothing is written to the registry.

**To update from v1.0:** run the new installer and press **Install**. Your `ayapi.ini`, saves and music are kept. The new settings below aren't added to an existing `ayapi.ini`, but they're on by default; to turn one off, add its line under `[Display]`.

**To remove it:** run the installer and press **Remove**. That deletes the new `AYAPI.DLL`, `hdmenus.pak` and `ayapi.ini` and puts `AYAPI_S3.DLL` back as `AYAPI.DLL`. Your `MUSIC` folder is left alone.

## Music

The game's music is CD audio. To hear it, rip the audio tracks of your Destruction Derby CD (any CD ripper) and put them in the game's `MUSIC` folder, named by their track number on the CD: `Track02.wav`, `Track03.wav` ... `Track15.wav` (`.mp3` also works). Track 1 is the data track. The game plays tracks 7 to 15 during races and menus.

## Settings

`ayapi.ini` in the game folder. Each setting has a short comment in the file.

| Setting | Default | |
|---|---|---|
| `Windowed` | `0` | `0` = borderless fullscreen, `1` = window (`WindowWidth` x `WindowHeight`). |
| `Stretch` | `0` | `0` = menus keep 4:3 with black side bars, `1` = stretch to fill. |
| `VSync` | `1` | Sync to the monitor's refresh. |
| `Supersample` | `1` | Render at 1x to 4x the screen height, then scale down (anti-aliasing). |
| `TextureFilter` | `1` | `1` = smooth textures, `0` = sharp pixels. |
| `FrameRateLimit` | `60` | The game loop's pace. The original waited for a 60 Hz refresh; leave it at 60. |
| `Interpolate` | `0` | `1` = draws in-between frames in races (very smooth, but steering feels delayed). `0` = the original 23.8 fps game rate. |
| `CarDetailDistance` | `0` | `0` = cars always full detail, `100` = the original detail switching. |
| `GpuRoad` | `1` | `1` = smooth GPU-drawn road and grass, `0` = the original software road. |
| `Widescreen` | `1` | `1` = wider view in races on a widescreen monitor, `0` = 4:3. |
| `PreciseModels` | `1` | `1` = steady scenery and cars, `0` = the original whole-pixel positions. |
| `Mipmaps` | `1` | `1` = less shimmer on distant textures. |
| `HdMenus` | `1` | `1` = sharper menu pictures, `0` = the original menus. |
| `NearBias` | `2000` | Widescreen: keeps walls and objects beside the camera visible (`0` = the original cut-off). |
| `MaxPolyCoord` | `12000` | Widescreen: drops broken polygons from objects behind the camera (`0` = off). |
| `Music` | `1` | Play music files from `MUSIC`. |
| `Log` | `0` | `1` to `4` writes `ayapi.log`, which helps when reporting a problem. |

The game's own detail options (track, grass, smoke, sprites, filtering, music volume) are still in its in-game menus and saved in `DD.CFG`.

## Status

v1.1. Tested on Windows 10 with an Nvidia card on a 120 Hz widescreen monitor: attract demo, menus, races on several tracks and the arena, fullscreen and windowed, CD music from files, clean exit.

Not checked yet with the sharper menus: the save page, joystick pages and multiplayer pages.

Known limits: smoke and car shadows still use the original whole-pixel positions, so they can jitter slightly; the in-between frames option (`Interpolate=1`) makes steering feel delayed, so it's off by default. Replays and the attract demo run at the original rate.
