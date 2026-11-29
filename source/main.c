/*
 * TomoMod Manager - a LayeredFS mod manager for Tomodachi Life (3DS)
 *
 * How it works:
 *   Mods live in   sdmc:/tomomod/mods/<ModName>/
 *     each mod folder contains a "romfs/" folder (and optionally code.ips,
 *     exheader.bin, etc.) laid out exactly as Luma3DS expects, plus an
 *     optional info.txt whose first line is shown as the description.
 *
 *   When you press START, the app rebuilds
 *     sdmc:/luma/titles/<TitleID>/
 *   from every ENABLED mod, in list order (mods lower in the list win
 *   file conflicts). Disabling every mod and applying removes the folder,
 *   giving you the vanilla game back.
 *
 *   Requires Luma3DS with "Enable game patching" turned on.
 */

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#define APP_VERSION "1.0.0"
#define ROOT_DIR    "sdmc:/tomomod"
#define MODS_DIR    ROOT_DIR "/mods"
#define BACKUP_DIR  ROOT_DIR "/backup"
#define CONFIG_FILE ROOT_DIR "/config.txt"
#define LUMA_DIR    "sdmc:/luma/titles"
#define MARKER_NAME ".tomomod"

#define MAX_MODS    128
#define NAME_LEN    96
#define DESC_LEN    160
#define PATH_LEN    1024
#define LIST_ROWS   22

typedef struct {
    const char *name;
    u64 tid;
    const char *tidStr;
} Region;

static const Region regions[] = {
    { "USA", 0x000400000008C500ULL, "000400000008C500" },
    { "EUR", 0x000400000008C400ULL, "000400000008C400" },
    { "JPN", 0x000400000008C300ULL, "000400000008C300" },
};
#define REGION_COUNT ((int)(sizeof(regions) / sizeof(regions[0])))

typedef struct {
    char name[NAME_LEN];
    char desc[DESC_LEN];
    bool enabled;
} Mod;

static Mod mods[MAX_MODS];
static int modCount = 0;
static int regionIdx = 0;
static bool regionInstalled[REGION_COUNT];
static bool dirty = false;

static PrintConsole topScreen, bottomScreen;

/* ------------------------------------------------------------------ */
/* Filesystem helpers                                                  */
/* ------------------------------------------------------------------ */

static bool path_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

static bool is_dir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static void mkdirs(const char *path) {
    char tmp[PATH_LEN];
    snprintf(tmp, sizeof(tmp), "%s", path);
    /* skip "sdmc:/" */
    char *start = strchr(tmp, '/');
    if (!start) return;
    for (char *p = start + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
}

/* Collect directory entry names (excluding . and ..) so we never modify a
 * directory while iterating it. Caller frees with free_names(). */
static char **list_names(const char *path, int *outCount) {
    *outCount = 0;
    DIR *d = opendir(path);
    if (!d) return NULL;
    int cap = 16, n = 0;
    char **names = malloc(sizeof(char *) * cap);
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (n == cap) {
            cap *= 2;
            names = realloc(names, sizeof(char *) * cap);
        }
        names[n++] = strdup(e->d_name);
    }
    closedir(d);
    *outCount = n;
    return names;
}

static void free_names(char **names, int n) {
    if (!names) return;
    for (int i = 0; i < n; i++) free(names[i]);
    free(names);
}

static int rm_rf(const char *path) {
    if (!is_dir(path)) return unlink(path);
    int n;
    char **names = list_names(path, &n);
    char child[PATH_LEN];
    for (int i = 0; i < n; i++) {
        snprintf(child, sizeof(child), "%s/%s", path, names[i]);
        rm_rf(child);
    }
    free_names(names, n);
    return rmdir(path);
}

static u8 copyBuf[128 * 1024];
static int filesCopied = 0;
static int copyErrors = 0;

static void refresh_screen(void) {
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}

static bool copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return false;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return false; }
    size_t r;
    bool ok = true;
    while ((r = fread(copyBuf, 1, sizeof(copyBuf), in)) > 0) {
        if (fwrite(copyBuf, 1, r, out) != r) { ok = false; break; }
    }
    fclose(in);
    fclose(out);
    return ok;
}

/* Recursively copy the contents of src into dst (overwriting). */
static void copy_tree(const char *src, const char *dst, bool topLevel) {
    int n;
    char **names = list_names(src, &n);
    char s[PATH_LEN], d[PATH_LEN];
    for (int i = 0; i < n; i++) {
        /* info.txt at a mod's top level is metadata, not game data */
        if (topLevel && !strcasecmp(names[i], "info.txt")) continue;
        snprintf(s, sizeof(s), "%s/%s", src, names[i]);
        snprintf(d, sizeof(d), "%s/%s", dst, names[i]);
        if (is_dir(s)) {
            mkdir(d, 0777);
            copy_tree(s, d, false);
        } else {
            if (copy_file(s, d)) filesCopied++;
            else copyErrors++;
            if (filesCopied % 25 == 0) {
                printf("\r  %d files copied...", filesCopied);
                refresh_screen();
            }
        }
    }
    free_names(names, n);
}

/* ------------------------------------------------------------------ */
/* Title detection                                                     */
/* ------------------------------------------------------------------ */

static void detect_regions(void) {
    for (int r = 0; r < REGION_COUNT; r++) regionInstalled[r] = false;
    if (R_FAILED(amInit())) return;

    FS_MediaType media[2] = { MEDIATYPE_SD, MEDIATYPE_GAME_CARD };
    for (int m = 0; m < 2; m++) {
        u32 count = 0;
        if (R_FAILED(AM_GetTitleCount(media[m], &count)) || count == 0) continue;
        u64 *ids = malloc(sizeof(u64) * count);
        if (!ids) continue;
        u32 read = 0;
        if (R_SUCCEEDED(AM_GetTitleList(&read, media[m], count, ids))) {
            for (u32 i = 0; i < read; i++)
                for (int r = 0; r < REGION_COUNT; r++)
                    if (ids[i] == regions[r].tid) regionInstalled[r] = true;
        }
        free(ids);
    }
    amExit();
}

/* ------------------------------------------------------------------ */
/* Mods & config                                                       */
/* ------------------------------------------------------------------ */

static void read_desc(Mod *mod) {
    char p[PATH_LEN];
    snprintf(p, sizeof(p), "%s/%s/info.txt", MODS_DIR, mod->name);
    mod->desc[0] = '\0';
    FILE *f = fopen(p, "r");
    if (!f) return;
    if (fgets(mod->desc, sizeof(mod->desc), f)) {
        mod->desc[strcspn(mod->desc, "\r\n")] = '\0';
    }
    fclose(f);
}

static int find_mod(const char *name) {
    for (int i = 0; i < modCount; i++)
        if (!strcmp(mods[i].name, name)) return i;
    return -1;
}

static int cmp_str(const void *a, const void *b) {
    return strcasecmp(*(const char *const *)a, *(const char *const *)b);
}

static void load_mods(void) {
    modCount = 0;

    /* 1. Config order first (only mods that still exist on SD). */
    FILE *f = fopen(CONFIG_FILE, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = '\0';
            if (!strncmp(line, "region=", 7)) {
                for (int r = 0; r < REGION_COUNT; r++)
                    if (!strcmp(line + 7, regions[r].name)) regionIdx = r;
            } else if (!strncmp(line, "mod=", 4) && strlen(line) > 6 && modCount < MAX_MODS) {
                bool en = line[4] == '1';
                const char *name = line + 6;
                char p[PATH_LEN];
                snprintf(p, sizeof(p), "%s/%s", MODS_DIR, name);
                if (is_dir(p) && find_mod(name) < 0) {
                    Mod *m = &mods[modCount++];
                    snprintf(m->name, sizeof(m->name), "%s", name);
                    m->enabled = en;
                }
            }
        }
        fclose(f);
    }

    /* 2. Any new folders on SD get appended (alphabetically, disabled). */
    int n;
    char **names = list_names(MODS_DIR, &n);
    if (names) {
        qsort(names, n, sizeof(char *), cmp_str);
        for (int i = 0; i < n && modCount < MAX_MODS; i++) {
            char p[PATH_LEN];
            snprintf(p, sizeof(p), "%s/%s", MODS_DIR, names[i]);
            if (!is_dir(p) || find_mod(names[i]) >= 0) continue;
            if (strlen(names[i]) >= NAME_LEN) continue;
            Mod *m = &mods[modCount++];
            snprintf(m->name, sizeof(m->name), "%s", names[i]);
            m->enabled = false;
        }
        free_names(names, n);
    }

    for (int i = 0; i < modCount; i++) read_desc(&mods[i]);
}

static void save_config(void) {
    FILE *f = fopen(CONFIG_FILE, "w");
    if (!f) return;
    fprintf(f, "region=%s\n", regions[regionIdx].name);
    for (int i = 0; i < modCount; i++)
        fprintf(f, "mod=%d %s\n", mods[i].enabled ? 1 : 0, mods[i].name);
    fclose(f);
}

/* Rebuild sdmc:/luma/titles/<TID>/ from enabled mods. */
static void apply_mods(void) {
    consoleSelect(&bottomScreen);
    consoleClear();
    printf("\x1b[1;1HApplying mods for %s...\n\n", regions[regionIdx].name);
    refresh_screen();

    char target[PATH_LEN], marker[PATH_LEN];
    snprintf(target, sizeof(target), "%s/%s", LUMA_DIR, regions[regionIdx].tidStr);
    snprintf(marker, sizeof(marker), "%s/%s", target, MARKER_NAME);

    if (is_dir(target)) {
        if (path_exists(marker)) {
            printf("Removing old mod files...\n");
            refresh_screen();
            rm_rf(target);
        } else {
            /* Folder was made by the user / another tool: keep it safe. */
            char backup[PATH_LEN];
            mkdirs(BACKUP_DIR);
            int i = 0;
            do {
                snprintf(backup, sizeof(backup), "%s/%s_%d", BACKUP_DIR,
                         regions[regionIdx].tidStr, i++);
            } while (path_exists(backup));
            printf("Existing mods found that weren't\nmade by TomoMod. Backing up to:\n%s\n\n",
                   backup + 5);
            refresh_screen();
            if (rename(target, backup) != 0) {
                printf("\x1b[31mBackup failed! Aborting.\x1b[0m\n");
                printf("\nPress any key.");
                while (aptMainLoop()) {
                    hidScanInput();
                    if (hidKeysDown()) break;
                    gspWaitForVBlank();
                }
                return;
            }
        }
    }

    int enabledCount = 0;
    for (int i = 0; i < modCount; i++) if (mods[i].enabled) enabledCount++;

    filesCopied = 0;
    copyErrors = 0;
    if (enabledCount > 0) {
        mkdirs(target);
        FILE *mk = fopen(marker, "w");
        if (mk) { fputs("Managed by TomoMod Manager. Do not edit.\n", mk); fclose(mk); }

        for (int i = 0; i < modCount; i++) {
            if (!mods[i].enabled) continue;
            char src[PATH_LEN];
            snprintf(src, sizeof(src), "%s/%s", MODS_DIR, mods[i].name);
            printf("\n> %.36s\n", mods[i].name);
            refresh_screen();
            copy_tree(src, target, true);
        }
    }

    save_config();
    dirty = false;

    printf("\n\n\x1b[32mDone!\x1b[0m %d mod(s), %d file(s).\n", enabledCount, filesCopied);
    if (copyErrors) printf("\x1b[31m%d file(s) failed to copy.\x1b[0m\n", copyErrors);
    if (enabledCount == 0) printf("All mods off: game is vanilla.\n");
    printf("\nMake sure Luma3DS 'Enable game\npatching' is ON (hold SELECT\nwhile booting).\n");
    printf("\nPress any key to continue.");
    refresh_screen();
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown()) break;
        gspWaitForVBlank();
    }
}

/* ------------------------------------------------------------------ */
/* UI                                                                  */
/* ------------------------------------------------------------------ */

static void draw(int cursor, int scroll, bool confirmQuit) {
    consoleSelect(&topScreen);
    consoleClear();
    printf("\x1b[1;1H\x1b[36mTomoMod Manager v" APP_VERSION "\x1b[0m");
    printf("\x1b[1;30HGame: \x1b[33m%s\x1b[0m%s", regions[regionIdx].name,
           regionInstalled[regionIdx] ? "" : "?");
    printf("\x1b[2;1H--------------------------------------------------");

    if (modCount == 0) {
        printf("\x1b[4;1HNo mods found.\n\n");
        printf(" Put each mod in its own folder in:\n");
        printf("   /tomomod/mods/<ModName>/romfs/...\n\n");
        printf(" Then press L to rescan.\n");
    }

    for (int row = 0; row < LIST_ROWS && scroll + row < modCount; row++) {
        int i = scroll + row;
        Mod *m = &mods[i];
        printf("\x1b[%d;1H%s%s %s %-40.40s\x1b[0m", row + 3,
               i == cursor ? "\x1b[47;30m" : "",
               i == cursor ? ">" : " ",
               m->enabled ? "\x1b[32m[ON ]" : "\x1b[31m[OFF]",
               m->name);
    }
    if (dirty) printf("\x1b[30;1H\x1b[33m* Changes not applied yet - press START\x1b[0m");

    consoleSelect(&bottomScreen);
    consoleClear();
    if (modCount > 0) {
        Mod *m = &mods[cursor];
        printf("\x1b[1;1H\x1b[36m%.40s\x1b[0m\n", m->name);
        printf("%s\n", m->desc[0] ? m->desc : "(no info.txt)");
        printf("Load order: %d of %d\n", cursor + 1, modCount);
    }
    printf("\x1b[8;1H----------------------------------------");
    printf(" A       Toggle mod on/off\n");
    printf(" X / Y   Move mod up / down in order\n");
    printf(" R       Turn ALL mods off\n");
    printf(" L       Rescan mods folder\n");
    printf(" SELECT  Change game region\n");
    printf(" START   Apply changes\n");
    printf(" B       Exit\n");
    printf("----------------------------------------");
    printf(" Lower in list = wins file conflicts.\n");
    if (!regionInstalled[regionIdx])
        printf("\x1b[33m %s version not detected.\n SELECT to switch region.\x1b[0m\n",
               regions[regionIdx].name);
    if (confirmQuit)
        printf("\x1b[29;1H\x1b[31mUnapplied changes! B again to quit.\x1b[0m");
}

int main(int argc, char **argv) {
    gfxInitDefault();
    consoleInit(GFX_TOP, &topScreen);
    consoleInit(GFX_BOTTOM, &bottomScreen);

    mkdirs(MODS_DIR);
    detect_regions();

    /* Default to the first region actually installed. */
    for (int r = 0; r < REGION_COUNT; r++)
        if (regionInstalled[r]) { regionIdx = r; break; }
    load_mods();           /* config may override region */

    int cursor = 0, scroll = 0;
    bool confirmQuit = false;
    bool redraw = true;

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        u32 repeat = hidKeysDownRepeat();

        if (down || repeat) redraw = true;

        if (down & KEY_B) {
            if (dirty && !confirmQuit) { confirmQuit = true; }
            else break;
        } else if (down) {
            confirmQuit = false;
        }

        if (modCount > 0) {
            if (repeat & KEY_DOWN) cursor = (cursor + 1) % modCount;
            if (repeat & KEY_UP)   cursor = (cursor - 1 + modCount) % modCount;
            if (repeat & KEY_RIGHT) { cursor += LIST_ROWS; if (cursor >= modCount) cursor = modCount - 1; }
            if (repeat & KEY_LEFT)  { cursor -= LIST_ROWS; if (cursor < 0) cursor = 0; }

            if (down & KEY_A) {
                mods[cursor].enabled = !mods[cursor].enabled;
                dirty = true;
            }
            if ((down & KEY_X) && cursor > 0) {
                Mod t = mods[cursor]; mods[cursor] = mods[cursor - 1]; mods[cursor - 1] = t;
                cursor--; dirty = true;
            }
            if ((down & KEY_Y) && cursor < modCount - 1) {
                Mod t = mods[cursor]; mods[cursor] = mods[cursor + 1]; mods[cursor + 1] = t;
                cursor++; dirty = true;
            }
            if (down & KEY_R) {
                for (int i = 0; i < modCount; i++) mods[i].enabled = false;
                dirty = true;
            }
        }

        if (down & KEY_L) {
            save_config();
            load_mods();
            if (cursor >= modCount) cursor = modCount ? modCount - 1 : 0;
        }
        if (down & KEY_SELECT) {
            regionIdx = (regionIdx + 1) % REGION_COUNT;
            dirty = true;
        }
        if (down & KEY_START) {
            apply_mods();
            redraw = true;
        }

        if (cursor < scroll) scroll = cursor;
        if (cursor >= scroll + LIST_ROWS) scroll = cursor - LIST_ROWS + 1;

        if (redraw) {
            draw(cursor, scroll, confirmQuit);
            redraw = false;
        }

        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }

    save_config();
    gfxExit();
    return 0;
}
