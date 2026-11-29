# TomoMod Manager

A 3DS homebrew app to turn Tomodachi Life mods on and off, and set their order. It works through Luma3DS game patching (LayeredFS).

## Building

GitHub Actions builds everything on each push to `main` (devkitARM, libcurl, mbedtls, zlib, quirc, makerom).
To regenerate the baked fonts: `python3 tools/gen_fonts.py`.

### Building the .cia (no PC needed)

1. Create a new GitHub repository (it can be private).
2. Upload **everything** in this folder, including the hidden `.github/workflows/build.yml` file.
   If uploading from a phone, use "Add file → Create new file" and type
   `.github/workflows/build.yml` as the name, then paste the contents.
3. Open the **Actions** tab. The "Build TomoMod Manager" job starts by itself (or click "Run workflow").
4. When it finishes (about 2–3 minutes), open **Releases**. It contains `TomoModManager.cia`, `TomoModManager.3dsx` and `qr.png`.

## Installing on the 3DS

1. Open **FBI** → **Remote Install** → **Scan QR Code**.
2. Point the camera at `qr.png` (open it on your phone or PC screen) and confirm.
3. TomoMod Manager appears on the HOME Menu.

Each build gets its own release and QR code. To update, scan the QR from the newest release.
(If the repo is private, FBI can't download from it. Make the repo public, or copy the .cia to your SD card and install it with FBI.)

## One-time setup

- Turn on Luma3DS **"Enable game patching"**: hold SELECT while powering on, check that option, then press START to save.

## Adding mods

**Scan a QR code (easiest):** tap **Scan QR** (or press R) and point the outer camera at a
QR code that links to a mod's `.zip`. TomoMod downloads it, asks you to name it, and installs it.
Dropbox, Google Drive and GitHub share links are converted to direct downloads automatically.
To make a QR for any mod, paste its direct .zip link into any QR code generator.

**From the SD card:** copy `.zip` files to `sdmc:/tomomod/zips/`, then tap **Add zip** (or press L).

**By hand:** put each mod in its own folder:

```
sdmc:/tomomod/mods/
    Cool Hair Pack/
        info.txt          <- optional description shown in the app
        romfs/            <- the mod's romfs files
        code.ips          <- optional code patch
```

Zips can be laid out any way: `romfs/` at the top, nested inside folders, or inside
`luma/titles/<TitleID>/`. TomoMod finds it. Zips with no `romfs` folder are treated as romfs contents.

## Controls

Touch screen: tap a switch to turn a mod on or off, tap a row to select it, drag to scroll.

| Button | Action |
|---|---|
| Up/Down | Select mod (Left/Right = page) |
| A | Toggle selected mod |
| X / Y | Move mod up / down (lower in list wins file conflicts) |
| R | Scan QR code |
| L | Install a zip from SD |
| SELECT | More options (delete, region, rescan, help) |
| START | **Apply** changes |
| B | Exit |

## Safety

- If `/luma/titles/<TitleID>/` already exists and TomoMod didn't make it,
  it is moved to `/tomomod/backup/` first. Nothing is deleted.
- Your Tomodachi Life save file is never touched. Still, back it up with Checkpoint before using mods.

## Title IDs used

| Region | Title ID |
|---|---|
| USA | 000400000008C500 |
| EUR | 000400000008C400 |
| JPN | 000400000008C300 |

The app checks which version is installed (on the SD card or the game card). If none is found, a `?` shows next to the region.
Check your copy's ID in FBI (Titles → Tomodachi Life). If it's different, edit the `regions[]` table in `source/main.c`.
