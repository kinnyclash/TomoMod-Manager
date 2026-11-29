# TomoMod Manager

A 3DS homebrew app to turn Tomodachi Life mods on and off, and set their order. It works through Luma3DS game patching (LayeredFS).

## Building the .cia (no PC needed)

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

Put each mod in its own folder on the SD card:

```
sdmc:/tomomod/mods/
    Cool Hair Pack/
        info.txt          <- optional, first line shown as description
        romfs/            <- the mod's romfs files, laid out like the game
    Custom Music/
        romfs/
        code.ips          <- optional code patch, supported too
```

Most Tomodachi Life mods ship as a `romfs` folder (sometimes inside a
`luma/titles/<TitleID>/` path). Just copy the folder that **contains** `romfs`
into its own mod folder.

## Controls

| Button | Action |
|---|---|
| Up/Down | Select mod (Left/Right = page) |
| A | Toggle mod ON/OFF |
| X / Y | Move mod up / down. Mods lower in the list win when two change the same file |
| R | Turn all mods off |
| L | Rescan the mods folder |
| SELECT | Switch game region (USA / EUR / JPN) |
| START | **Apply** (writes files to `/luma/titles/<TitleID>/`) |
| B | Exit |

Turning all mods off and pressing START restores the unmodded game.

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
