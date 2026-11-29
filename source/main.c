/*
 * TomoMod Manager v2 - a LayeredFS mod manager for Tomodachi Life (3DS)
 *
 *   Mods live in  sdmc:/tomomod/mods/<ModName>/  (romfs/, code.ips, info.txt)
 *   Zips to install from SD go in  sdmc:/tomomod/zips/
 *   Applying rebuilds  sdmc:/luma/titles/<TitleID>/  from the enabled mods.
 */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <sys/stat.h>

#include "ui.h"
#include "fsutil.h"
#include "zipx.h"
#include "net.h"
#include "qrscan.h"

#define APP_VERSION "2.0"
#define ROOT_DIR    "sdmc:/tomomod"
#define MODS_DIR    ROOT_DIR "/mods"
#define ZIPS_DIR    ROOT_DIR "/zips"
#define TMP_DIR     ROOT_DIR "/tmp"
#define BACKUP_DIR  ROOT_DIR "/backup"
#define CONFIG_FILE ROOT_DIR "/config.txt"
#define LUMA_DIR    "sdmc:/luma/titles"
#define MARKER_NAME ".tomomod"

#define MAX_MODS 128
#define NAME_LEN 96
#define DESC_LEN 200

/* bottom-screen layout */
#define HEAD_H   30
#define LIST_Y   30
#define LIST_H   168
#define ROW_H    42
#define BAR_Y    203
#define BTN_H    32
#define BTN_W    74

typedef struct { const char *name; u64 tid; const char *tidStr; } Region;
static const Region regions[] = {
    { "USA", 0x000400000008C300ULL, "000400000008C300" },
    { "EUR", 0x000400000008C400ULL, "000400000008C400" },
    { "JPN", 0x000400000008C500ULL, "000400000008C500" },
};
#define REGION_COUNT 3

typedef struct { char name[NAME_LEN]; char desc[DESC_LEN]; bool enabled; } Mod;

static Mod mods[MAX_MODS];
static int modCount = 0, cursor = 0, scrollY = 0;
static int regionIdx = 0;
static bool regionInstalled[REGION_COUNT];
static bool dirty = false;

static char toastMsg[128];
static u64 toastUntil = 0;
static bool toastGood = true;

static void toast(const char *msg, bool good) {
    snprintf(toastMsg, sizeof(toastMsg), "%s", msg);
    toastUntil = osGetTime() + 3000;
    toastGood = good;
}

static bool in_rect(int px, int py, int x, int y, int w, int h) {
    return px >= x && py >= y && px < x + w && py < y + h;
}

/* ================================================================== */
/* data                                                                */
/* ================================================================== */

static void read_desc(Mod *m) {
    char p[PATH_LEN];
    snprintf(p, sizeof(p), "%s/%s/info.txt", MODS_DIR, m->name);
    m->desc[0] = '\0';
    FILE *f = fopen(p, "r");
    if (!f) return;
    size_t n = fread(m->desc, 1, sizeof(m->desc) - 1, f);
    m->desc[n] = '\0';
    fclose(f);
    /* trim trailing whitespace */
    while (n > 0 && isspace((unsigned char)m->desc[n - 1])) m->desc[--n] = '\0';
}

static int find_mod(const char *name) {
    for (int i = 0; i < modCount; i++) if (!strcmp(mods[i].name, name)) return i;
    return -1;
}

static int cmp_str(const void *a, const void *b) {
    return strcasecmp(*(const char *const *)a, *(const char *const *)b);
}

static void save_config(void) {
    FILE *f = fopen(CONFIG_FILE, "w");
    if (!f) return;
    fprintf(f, "region=%s\n", regions[regionIdx].name);
    for (int i = 0; i < modCount; i++)
        fprintf(f, "mod=%d %s\n", mods[i].enabled ? 1 : 0, mods[i].name);
    fclose(f);
}

static void load_mods(void) {
    modCount = 0;
    FILE *f = fopen(CONFIG_FILE, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = '\0';
            if (!strncmp(line, "region=", 7)) {
                for (int r = 0; r < REGION_COUNT; r++)
                    if (!strcmp(line + 7, regions[r].name)) regionIdx = r;
            } else if (!strncmp(line, "mod=", 4) && strlen(line) > 6 && modCount < MAX_MODS) {
                const char *name = line + 6;
                char p[PATH_LEN];
                snprintf(p, sizeof(p), "%s/%s", MODS_DIR, name);
                if (strlen(name) < NAME_LEN && is_dir(p) && find_mod(name) < 0) {
                    Mod *m = &mods[modCount++];
                    snprintf(m->name, sizeof(m->name), "%s", name);
                    m->enabled = line[4] == '1';
                }
            }
        }
        fclose(f);
    }
    int n;
    char **names = list_names(MODS_DIR, &n);
    if (names) {
        qsort(names, n, sizeof(char *), cmp_str);
        for (int i = 0; i < n && modCount < MAX_MODS; i++) {
            char p[PATH_LEN];
            snprintf(p, sizeof(p), "%s/%s", MODS_DIR, names[i]);
            if (!is_dir(p) || find_mod(names[i]) >= 0 || strlen(names[i]) >= NAME_LEN) continue;
            Mod *m = &mods[modCount++];
            snprintf(m->name, sizeof(m->name), "%s", names[i]);
            m->enabled = false;
        }
        free_names(names, n);
    }
    for (int i = 0; i < modCount; i++) read_desc(&mods[i]);
    if (cursor >= modCount) cursor = modCount ? modCount - 1 : 0;
}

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
        if (R_SUCCEEDED(AM_GetTitleList(&read, media[m], count, ids)))
            for (u32 i = 0; i < read; i++)
                for (int r = 0; r < REGION_COUNT; r++)
                    if (ids[i] == regions[r].tid) regionInstalled[r] = true;
        free(ids);
    }
    amExit();
}

static int enabled_count(void) {
    int n = 0;
    for (int i = 0; i < modCount; i++) if (mods[i].enabled) n++;
    return n;
}

/* ================================================================== */
/* drawing: main screens                                               */
/* ================================================================== */

static void draw_top(void) {
    Canvas *c = &top;
    /* header */
    fill_rect(c, 0, 0, 400, 38, C_ACCENT);
    fill_rect(c, 0, 38, 400, 3, C_ACCENT_DK);
    draw_icon(c, &font_icons, ICON_STAR, 12, 10, C_WHITE);
    int tw = draw_text(c, &font_title, 32, 8, "TomoMod Manager", C_WHITE);
    draw_text(c, &font_small, 36 + tw, 16, "v" APP_VERSION, RGB(255, 222, 200));

    /* region chip */
    char chip[24];
    snprintf(chip, sizeof(chip), "%s", regions[regionIdx].name);
    int cw = text_width(&font_bold, chip) + 36;
    fill_rrect_a(c, 400 - cw - 10, 8, cw, 23, 11, C_WHITE, 60);
    draw_icon(c, &font_icons, regionInstalled[regionIdx] ? ICON_CHECK : ICON_WARN,
              400 - cw, 11, C_WHITE);
    draw_text(c, &font_bold, 400 - cw + 18, 10, chip, C_WHITE);

    /* main card */
    int x = 14, y = 52, w = 372, h = 116;
    card(c, x, y, w, h, 14, C_CARD);
    if (modCount == 0) {
        draw_icon_center(c, &font_icons_big, ICON_STAR, x + 40, y + 50, C_ACCENT);
        draw_text(c, &font_title, x + 78, y + 18, "Let's add your first mod!", C_INK);
        draw_text_wrap(c, &font_body, x + 78, y + 46, w - 92, 4,
                       "Tap Scan QR on the touch screen and point the camera at a mod's "
                       "QR code, or put .zip files in /tomomod/zips/ and tap Add zip.",
                       C_MUTED);
    } else {
        Mod *m = &mods[cursor];
        /* status pill */
        const char *st = m->enabled ? "ON" : "OFF";
        int pw = text_width(&font_bold, st) + 22;
        fill_rrect(c, x + w - pw - 14, y + 14, pw, 22, 11, m->enabled ? C_TEAL : C_OFF);
        draw_text_center(c, &font_bold, x + w - pw / 2 - 14, y + 16, st, C_WHITE);

        draw_text_fit(c, &font_title, x + 16, y + 12, w - pw - 44, m->name, C_INK);
        fill_rect(c, x + 16, y + 42, w - 32, 1, C_LINE);
        draw_text_wrap(c, &font_body, x + 16, y + 49, w - 32, 3,
                       m->desc[0] ? m->desc : "No description. Add an info.txt to this mod's "
                                              "folder to show one here.",
                       m->desc[0] ? C_INK : C_MUTED);
        char ord[64];
        snprintf(ord, sizeof(ord), "Load order %d of %d", cursor + 1, modCount);
        draw_text(c, &font_small, x + 16, y + h - 20, ord, C_MUTED);
        draw_text(c, &font_small, x + w - 16 - text_width(&font_small, "Lower in list wins conflicts"),
                  y + h - 20, "Lower in list wins conflicts", C_MUTED);
    }

    /* status banner / toast */
    int by = 178;
    bool showToast = osGetTime() < toastUntil;
    u16 bg, fg;
    int icon;
    const char *msg;
    char tmp[96];
    if (showToast) {
        bg = toastGood ? C_OK_BG : RGB(255, 225, 225);
        fg = toastGood ? C_TEAL_DK : C_RED;
        icon = toastGood ? ICON_CHECK : ICON_WARN;
        msg = toastMsg;
    } else if (dirty) {
        bg = C_WARN_BG; fg = RGB(176, 112, 0); icon = ICON_WARN;
        msg = "Not applied yet - press START or tap Apply";
    } else {
        bg = C_OK_BG; fg = C_TEAL_DK; icon = ICON_CHECK;
        if (modCount == 0) snprintf(tmp, sizeof(tmp), "No mods installed yet");
        else snprintf(tmp, sizeof(tmp), "Up to date - %d of %d mods active", enabled_count(), modCount);
        msg = tmp;
    }
    fill_rrect(c, 14, by, 372, 26, 13, bg);
    draw_icon(c, &font_icons, icon, 26, by + 5, fg);
    draw_text_fit(c, &font_body, 46, by + 5, 330, msg, fg);

    /* control hints */
    int hx = 16, hy = 214;
    struct { const char *k; const char *t; u16 col; } hints[] = {
        { "A", "Toggle", RGB(232, 76, 76) },
        { "X", "/", RGB(64, 132, 230) },
        { "Y", "Move", RGB(40, 170, 90) },
        { "R", "Scan", C_MUTED },
        { "START", "Apply", C_MUTED },
        { "SELECT", "More", C_MUTED },
    };
    for (int i = 0; i < 6; i++) {
        draw_keycap(c, hx, hy, hints[i].k, hints[i].col);
        hx += (text_width(&font_small, hints[i].k) + 10 < 18 ? 18 : text_width(&font_small, hints[i].k) + 10) + 3;
        hx += draw_text(c, &font_small, hx, hy + 1, hints[i].t, C_INK) + (i == 1 ? 3 : 10);
    }
}

static void draw_bottom(int pressedBtn) {
    Canvas *c = &bot;
    /* header */
    draw_text(c, &font_bold, 12, 7, "My Mods", C_INK);
    char cnt[32];
    snprintf(cnt, sizeof(cnt), "%d of %d on", enabled_count(), modCount);
    draw_text(c, &font_small, 308 - text_width(&font_small, cnt), 9, cnt, C_MUTED);

    /* list */
    canvas_clip(c, 0, LIST_Y, 320, LIST_H);
    if (modCount == 0) {
        card(c, 10, LIST_Y + 14, 300, 120, 14, C_CARD);
        draw_qr_glyph(c, 140, LIST_Y + 28, 40, C_ACCENT);
        draw_text_center(c, &font_bold, 160, LIST_Y + 76, "No mods yet", C_INK);
        draw_text_center(c, &font_small, 160, LIST_Y + 96, "Tap Scan QR below to add one", C_MUTED);
    }
    for (int i = 0; i < modCount; i++) {
        int ry = LIST_Y + i * ROW_H - scrollY + 3;
        if (ry + ROW_H < LIST_Y || ry > LIST_Y + LIST_H) continue;
        Mod *m = &mods[i];
        int rx = 8, rw = 298, rh = ROW_H - 6;
        bool sel = i == cursor;
        if (sel) {
            fill_rrect(c, rx - 2, ry - 2, rw + 4, rh + 4, 12, C_ACCENT);
            fill_rrect(c, rx, ry, rw, rh, 10, C_CARD);
        } else {
            fill_rrect_a(c, rx, ry + 2, rw, rh, 10, C_SHADOW, 18);
            fill_rrect(c, rx, ry, rw, rh, 10, C_CARD);
        }
        /* colour dot shows state at a glance */
        fill_circle(c, rx + 14, ry + rh / 2, 5, m->enabled ? C_TEAL : C_OFF);
        draw_text_fit(c, &font_body, rx + 26, ry + 3, rw - 90, m->name, C_INK);
        draw_text_fit(c, &font_small, rx + 26, ry + 20, rw - 90,
                      m->desc[0] ? m->desc : (m->enabled ? "Active" : "Off"), C_MUTED);
        draw_toggle(c, rx + rw - 52, ry + (rh - 24) / 2, m->enabled);
    }
    /* scrollbar */
    int content = modCount * ROW_H;
    if (content > LIST_H) {
        int th = LIST_H * LIST_H / content;
        if (th < 16) th = 16;
        int ty = LIST_Y + (LIST_H - th) * scrollY / (content - LIST_H);
        fill_rrect(c, 312, ty, 4, th, 2, RGB(230, 190, 160));
    }
    canvas_noclip(c);

    /* action bar */
    fill_rect(c, 0, BAR_Y - 5, 320, 1, C_LINE);
    const char *labels[4] = { "Scan QR", "Add zip", "Apply", "More" };
    for (int i = 0; i < 4; i++) {
        u16 bg = C_CARD, fg = C_INK;
        if (i == 0) { bg = C_TEAL; fg = C_WHITE; }
        if (i == 2) { bg = dirty ? C_ACCENT : C_CARD; fg = dirty ? C_WHITE : C_MUTED; }
        draw_button(c, 6 + i * (BTN_W + 4), BAR_Y, BTN_W, BTN_H, labels[i], bg, fg, pressedBtn == i);
    }
}

static void draw_main(int pressedBtn) {
    ui_clear_bg();
    draw_top();
    draw_bottom(pressedBtn);
}

static void dim(Canvas *c, u8 a) { fill_rect_a(c, 0, 0, c->w, c->h, RGB(40, 20, 10), a); }

/* ================================================================== */
/* dialogs                                                             */
/* ================================================================== */

/* Modal message with up to 3 buttons. A = focused, B = last button. */
static int dialog(const char *title, const char *msg, const char **btns, int nb) {
    int focus = 0, pressed = -1, result = -1;
    int w = 292, x = 14;
    int msgLines = 5;
    int h = 84 + msgLines * (font_body.height + 1);
    int y = (240 - h) / 2;
    int bw = (w - 24 - (nb - 1) * 8) / nb;
    touchPosition tp = {0, 0}, last = {0, 0};

    while (aptMainLoop() && result < 0) {
        hidScanInput();
        u32 down = hidKeysDown(), up = hidKeysUp(), held = hidKeysHeld();
        if (down & (KEY_LEFT | KEY_UP)) focus = (focus + nb - 1) % nb;
        if (down & (KEY_RIGHT | KEY_DOWN)) focus = (focus + 1) % nb;
        if (down & KEY_A) result = focus;
        if (down & KEY_B) result = nb - 1;
        if (held & KEY_TOUCH) {
            hidTouchRead(&tp);
            last = tp;
            pressed = -1;
            for (int i = 0; i < nb; i++)
                if (in_rect(tp.px, tp.py, x + 12 + i * (bw + 8), y + h - 46, bw, 36)) pressed = i;
        }
        if (up & KEY_TOUCH) {
            for (int i = 0; i < nb; i++)
                if (in_rect(last.px, last.py, x + 12 + i * (bw + 8), y + h - 46, bw, 36)) result = i;
            pressed = -1;
        }

        draw_main(-1);
        dim(&top, 90);
        dim(&bot, 120);
        card(&bot, x, y, w, h, 16, C_CARD);
        draw_text_fit(&bot, &font_title, x + 14, y + 14, w - 28, title, C_INK);
        draw_text_wrap(&bot, &font_body, x + 14, y + 44, w - 28, msgLines, msg, C_MUTED);
        for (int i = 0; i < nb; i++) {
            bool primary = i == 0;
            u16 bg = primary ? C_ACCENT : RGB(246, 236, 228);
            u16 fg = primary ? C_WHITE : C_INK;
            int bx = x + 12 + i * (bw + 8), by = y + h - 46;
            if (i == focus) fill_rrect(&bot, bx - 3, by - 3, bw + 6, 38 + 4, 14, C_TEAL);
            draw_button(&bot, bx, by, bw, 34, btns[i], bg, fg, pressed == i);
        }
        ui_present();
    }
    return result < 0 ? nb - 1 : result;
}

static void message(const char *title, const char *msg) {
    const char *ok[] = { "OK" };
    dialog(title, msg, ok, 1);
}

/* Scrollable list menu (bottom screen). Returns index or -1. */
static int menu(const char *title, const char **items, int n, int sel) {
    const int x = 14, y = 12, w = 292, h = 216, rowH = 32;
    const int listY = y + 44, listH = h - 44 - 10;
    int visible = listH / rowH;
    int top0 = 0, pressed = -1, result = -2;
    touchPosition tp = {0, 0}, last = {0, 0};
    if (sel < 0 || sel >= n) sel = 0;

    while (aptMainLoop() && result == -2) {
        hidScanInput();
        u32 down = hidKeysDown(), up = hidKeysUp(), held = hidKeysHeld();
        u32 rep = hidKeysDownRepeat();
        if (rep & KEY_DOWN) sel = (sel + 1) % n;
        if (rep & KEY_UP) sel = (sel + n - 1) % n;
        if (down & KEY_A) result = sel;
        if (down & KEY_B) result = -1;
        if (held & KEY_TOUCH) {
            hidTouchRead(&tp);
            last = tp;
            pressed = -1;
            if (in_rect(tp.px, tp.py, x, listY, w, visible * rowH))
                pressed = top0 + (tp.py - listY) / rowH;
        }
        if (up & KEY_TOUCH) {
            if (!in_rect(last.px, last.py, x, y, w, h)) result = -1;   /* tap outside = close */
            else if (pressed >= 0 && pressed < n) result = pressed;
            pressed = -1;
        }
        if (sel < top0) top0 = sel;
        if (sel >= top0 + visible) top0 = sel - visible + 1;

        draw_main(-1);
        dim(&top, 90);
        dim(&bot, 120);
        card(&bot, x, y, w, h, 16, C_CARD);
        draw_text_fit(&bot, &font_title, x + 14, y + 12, w - 60, title, C_INK);
        draw_text(&bot, &font_small, x + w - 14 - text_width(&font_small, "B: close"), y + 18,
                  "B: close", C_MUTED);
        for (int r = 0; r < visible && top0 + r < n; r++) {
            int i = top0 + r;
            int ry = listY + r * rowH;
            if (i == sel || i == pressed)
                fill_rrect(&bot, x + 8, ry, w - 16, rowH - 4, 10, i == pressed ? C_LINE : RGB(255, 236, 222));
            if (i == sel) fill_rrect(&bot, x + 8, ry + 6, 4, rowH - 16, 2, C_ACCENT);
            draw_text_fit(&bot, &font_body, x + 20, ry + 6, w - 40, items[i], C_INK);
        }
        if (n > visible) {
            int th = listH * visible / n;
            int ty = listY + (listH - th) * top0 / (n - visible);
            fill_rrect(&bot, x + w - 8, ty, 4, th, 2, RGB(230, 190, 160));
        }
        ui_present();
    }
    return result == -2 ? -1 : result;
}

/* ================================================================== */
/* progress                                                            */
/* ================================================================== */

static const char *progTitle = "";
static bool progCancellable = false;
static u64 progLastDraw = 0;
static u64 progStart = 0;

static void progress_begin(const char *title, bool cancellable) {
    progTitle = title;
    progCancellable = cancellable;
    progLastDraw = 0;
    progStart = osGetTime();
}

static bool progress_draw(const char *label, float frac) {
    hidScanInput();
    if (progCancellable && (hidKeysDown() & KEY_B)) return false;
    u64 now = osGetTime();
    if (now - progLastDraw < 60 && frac < 1.0f) return true;
    progLastDraw = now;
    if (!aptMainLoop()) return false;

    draw_main(-1);
    dim(&top, 120);
    dim(&bot, 120);
    card(&top, 50, 64, 300, 112, 16, C_CARD);
    draw_text_center(&top, &font_title, 200, 78, progTitle, C_INK);
    if (frac >= 0) {
        draw_progress(&top, 74, 116, 252, 14, frac);
        char pct[16];
        snprintf(pct, sizeof(pct), "%d%%", (int)(frac * 100));
        draw_text_center(&top, &font_bold, 200, 136, pct, C_TEAL_DK);
    } else {
        /* unknown size: bouncing bar */
        int t = (int)((now - progStart) / 4 % 400);
        int bx = t < 200 ? t : 400 - t;
        fill_rrect(&top, 74, 116, 252, 14, 7, C_LINE);
        fill_rrect(&top, 74 + bx * 192 / 200, 116, 60, 14, 7, C_TEAL);
    }
    canvas_clip(&top, 64, 150, 272, 20);
    draw_text_center(&top, &font_small, 200, 154, label ? label : "", C_MUTED);
    canvas_noclip(&top);

    card(&bot, 30, 80, 260, 80, 16, C_CARD);
    draw_text_center(&bot, &font_bold, 160, 96, "Please wait...", C_INK);
    draw_text_center(&bot, &font_small, 160, 120,
                     progCancellable ? "Press B to cancel" : "Don't turn off your system", C_MUTED);
    ui_present();
    return true;
}

static bool dl_progress(double now, double total) {
    char lbl[64];
    if (total > 0) snprintf(lbl, sizeof(lbl), "%.1f MB of %.1f MB", now / 1048576.0, total / 1048576.0);
    else snprintf(lbl, sizeof(lbl), "%.1f MB downloaded", now / 1048576.0);
    return progress_draw(lbl, total > 0 ? (float)(now / total) : -1.0f);
}

/* ================================================================== */
/* actions                                                             */
/* ================================================================== */

static void ensure_visible(void) {
    if (cursor * ROW_H < scrollY) scrollY = cursor * ROW_H;
    if ((cursor + 1) * ROW_H > scrollY + LIST_H) scrollY = (cursor + 1) * ROW_H - LIST_H;
    int maxS = modCount * ROW_H - LIST_H;
    if (maxS < 0) maxS = 0;
    if (scrollY > maxS) scrollY = maxS;
    if (scrollY < 0) scrollY = 0;
}

static void apply_mods(void) {
    char target[PATH_LEN], marker[PATH_LEN];
    snprintf(target, sizeof(target), "%s/%s", LUMA_DIR, regions[regionIdx].tidStr);
    snprintf(marker, sizeof(marker), "%s/%s", target, MARKER_NAME);

    progress_begin("Applying mods", false);
    progress_draw("Preparing...", 0);

    if (is_dir(target)) {
        if (path_exists(marker)) {
            progress_draw("Removing old mod files...", 0);
            rm_rf(target);
        } else {
            char backup[PATH_LEN];
            mkdirs(BACKUP_DIR);
            int i = 0;
            do {
                snprintf(backup, sizeof(backup), "%s/%s_%d", BACKUP_DIR, regions[regionIdx].tidStr, i++);
            } while (path_exists(backup));
            if (rename(target, backup) != 0) {
                message("Couldn't apply", "There are existing Tomodachi Life mods that TomoMod "
                        "didn't install, and backing them up failed. Nothing was changed.");
                return;
            }
            toast("Your old mods were backed up to /tomomod/backup", true);
        }
    }

    int en = enabled_count(), total = 0, done = 0, errors = 0;
    char src[PATH_LEN];
    for (int i = 0; i < modCount; i++) {
        if (!mods[i].enabled) continue;
        snprintf(src, sizeof(src), "%s/%s", MODS_DIR, mods[i].name);
        total += count_files(src);
    }
    if (en > 0) {
        mkdirs(target);
        FILE *mk = fopen(marker, "w");
        if (mk) { fputs("Managed by TomoMod Manager. Do not edit.\n", mk); fclose(mk); }
        for (int i = 0; i < modCount; i++) {
            if (!mods[i].enabled) continue;
            snprintf(src, sizeof(src), "%s/%s", MODS_DIR, mods[i].name);
            copy_tree(src, target, true, &done, total, &errors, progress_draw);
        }
    }
    save_config();
    dirty = false;
    progress_draw("Done", 1.0f);

    char msg[256];
    if (errors)
        snprintf(msg, sizeof(msg), "%d file(s) couldn't be copied. Your SD card may be full "
                 "or write-protected.", errors);
    else if (en == 0)
        snprintf(msg, sizeof(msg), "All mods are off, so Tomodachi Life (%s) will start "
                 "normally.", regions[regionIdx].name);
    else
        snprintf(msg, sizeof(msg), "%d mod%s (%d files) will load next time you start "
                 "Tomodachi Life (%s).\n\nTip: Luma's \"Enable game patching\" must be on.",
                 en, en == 1 ? "" : "s", done, regions[regionIdx].name);
    message(errors ? "Applied with errors" : "Mods applied!", msg);
}

static bool keyboard(const char *hint, const char *initial, char *out, int outLen) {
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, 60);
    swkbdSetHintText(&kb, hint);
    swkbdSetInitialText(&kb, initial);
    swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    swkbdSetButton(&kb, SWKBD_BUTTON_LEFT, "Cancel", false);
    swkbdSetButton(&kb, SWKBD_BUTTON_RIGHT, "OK", true);
    SwkbdButton b = swkbdInputText(&kb, out, outLen);
    return b == SWKBD_BUTTON_RIGHT;
}

static void name_from_path(const char *path, char *out, int outLen) {
    const char *base = path;
    for (const char *p = path; *p && *p != '?' && *p != '#'; p++) if (*p == '/') base = p + 1;
    int i = 0;
    for (const char *p = base; *p && *p != '?' && *p != '#' && i < outLen - 1; p++) {
        if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
            char hx[3] = { p[1], p[2], 0 };
            out[i++] = (char)strtol(hx, NULL, 16);
            p += 2;
        } else out[i++] = (*p == '+' || *p == '_') ? ' ' : *p;
    }
    out[i] = '\0';
    int len = strlen(out);
    if (len > 4 && !strcasecmp(out + len - 4, ".zip")) out[len - 4] = '\0';
    if (!strncmp(out, "uc", 3) || strlen(out) < 2) snprintf(out, outLen, "New Mod");
    sanitize_name(out);
}

static void install_zip(const char *zipPath, const char *defaultName) {
    char name[64];
    if (!keyboard("Name this mod", defaultName, name, sizeof(name))) return;
    sanitize_name(name);

    char dest[PATH_LEN], finalName[NAME_LEN];
    snprintf(finalName, sizeof(finalName), "%s", name);
    snprintf(dest, sizeof(dest), "%s/%s", MODS_DIR, finalName);
    for (int i = 2; path_exists(dest) && i < 100; i++) {
        snprintf(finalName, sizeof(finalName), "%s %d", name, i);
        snprintf(dest, sizeof(dest), "%s/%s", MODS_DIR, finalName);
    }
    if (modCount >= MAX_MODS) { message("Too many mods", "Delete some mods first."); return; }

    mkdirs(dest);
    char err[192] = "";
    progress_begin("Installing mod", true);
    if (!zip_install_mod(zipPath, dest, progress_draw, err, sizeof(err))) {
        rm_rf(dest);
        message("Install failed", err);
        return;
    }

    Mod *m = &mods[modCount++];
    snprintf(m->name, sizeof(m->name), "%s", finalName);
    m->enabled = true;
    read_desc(m);
    cursor = modCount - 1;
    ensure_visible();
    dirty = true;
    save_config();

    char msg[256];
    snprintf(msg, sizeof(msg), "\"%s\" was added and turned on.\n\nApply now to put it in the game?",
             finalName);
    const char *b[] = { "Apply now", "Later" };
    if (dialog("Mod installed!", msg, b, 2) == 0) apply_mods();
}

static void draw_corner(Canvas *c, int x, int y, int dx, int dy) {
    fill_rect(c, dx > 0 ? x : x - 24, y - 2, 24, 4, C_WHITE);
    fill_rect(c, x - 2, dy > 0 ? y : y - 24, 4, 24, C_WHITE);
}

static void act_scan(void) {
    if (!qr_open()) {
        char msg[200];
        snprintf(msg, sizeof(msg), "The camera couldn't start.\n%s\n\nTry again, or restart the 3DS if it keeps happening.",
                 qr_error()[0] ? qr_error() : "Unknown error");
        qr_close();
        message("Camera error", msg);
        return;
    }
    char result[1024];
    bool got = false, cancelPressed = false;
    touchPosition tp = {0, 0}, last = {0, 0};
    u64 startedAt = osGetTime();
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown(), up = hidKeysUp(), held = hidKeysHeld();
        if (down & KEY_B) break;
        if (held & KEY_TOUCH) { hidTouchRead(&tp); last = tp; cancelPressed = in_rect(tp.px, tp.py, 60, 186, 200, 38); }
        if ((up & KEY_TOUCH) && in_rect(last.px, last.py, 60, 186, 200, 38)) break;
        if (!(held & KEY_TOUCH)) cancelPressed = false;

        u16 *frame;
        got = qr_frame(&frame, result, sizeof(result));

        /* top: live camera with a viewfinder */
        ui_clear_bg();
        blit565(&top, frame, CAM_W, CAM_H, 0, 0);
        fill_rect_a(&top, 0, 0, 400, 20, C_BLACK, 110);
        fill_rect_a(&top, 0, 220, 400, 20, C_BLACK, 110);
        fill_rect_a(&top, 0, 20, 90, 200, C_BLACK, 110);
        fill_rect_a(&top, 310, 20, 90, 200, C_BLACK, 110);
        draw_corner(&top, 90, 20, 1, 1);
        draw_corner(&top, 310, 20, -1, 1);
        draw_corner(&top, 90, 220, 1, -1);
        draw_corner(&top, 310, 220, -1, -1);
        draw_text_center(&top, &font_small, 200, 3, "Fit the QR code inside the frame", C_WHITE);
        if (qr_frames() == 0 && osGetTime() - startedAt > 2000) {
            /* camera is on but no pictures are arriving */
            fill_rect_a(&top, 0, 0, 400, 210, C_BLACK, 200);
            draw_text_center(&top, &font_bold, 200, 92, "No camera picture", C_WHITE);
            draw_text_center(&top, &font_small, 200, 118,
                             qr_error()[0] ? qr_error() : "The outer camera isn't sending frames.", C_WHITE);
            draw_text_center(&top, &font_small, 200, 138, "Press B to go back and try again", C_WHITE);
        }

        /* bottom: instructions */
        canvas_noclip(&bot);
        card(&bot, 14, 14, 292, 158, 16, C_CARD);
        fill_rrect(&bot, 30, 30, 56, 56, 14, RGB(255, 236, 222));
        draw_qr_glyph(&bot, 37, 37, 42, C_ACCENT);
        draw_text(&bot, &font_title, 100, 32, "Scan a mod", C_INK);
        draw_text(&bot, &font_small, 100, 58, "Looking for a QR code...", C_TEAL_DK);
        draw_text_wrap(&bot, &font_body, 30, 98, 262, 4,
                       "Point the outer camera at a QR code that links to a mod's .zip file. "
                       "Hold it 15-25 cm away in good light.", C_MUTED);
        draw_button(&bot, 60, 186, 200, 36, "Cancel", C_CARD, C_INK, cancelPressed);
        ui_present();
        if (got) break;
    }
    qr_close();
    if (!got) return;

    if (strncasecmp(result, "http://", 7) && strncasecmp(result, "https://", 8)) {
        char msg[300];
        snprintf(msg, sizeof(msg), "This QR code says:\n\"%.120s\"\n\nTomoMod needs a QR code "
                 "that links to a mod's .zip file.", result);
        message("That's not a link", msg);
        return;
    }
    char url[1024];
    net_fix_url(result, url, sizeof(url));
    const char *b[] = { "Download", "Cancel" };
    if (dialog("Download this mod?", url, b, 2) != 0) return;

    mkdirs(TMP_DIR);
    char tmp[PATH_LEN];
    snprintf(tmp, sizeof(tmp), "%s/download.zip", TMP_DIR);
    char err[192] = "";
    progress_begin("Downloading", true);
    bool ok = net_download(url, tmp, dl_progress, err, sizeof(err));
    net_exit();
    if (!ok) { message("Download failed", err); return; }

    char name[64];
    name_from_path(url, name, sizeof(name));
    install_zip(tmp, name);
    remove(tmp);
}

static void act_add_zip(void) {
    mkdirs(ZIPS_DIR);
    int n;
    char **names = list_names(ZIPS_DIR, &n);
    const char *items[64];
    int k = 0;
    for (int i = 0; i < n && k < 64; i++) {
        int len = strlen(names[i]);
        if (len > 4 && !strcasecmp(names[i] + len - 4, ".zip")) items[k++] = names[i];
    }
    if (k == 0) {
        message("No zip files found", "Copy mod .zip files to the /tomomod/zips/ folder on your "
                "SD card, then tap Add zip again. Or use Scan QR to download one.");
        free_names(names, n);
        return;
    }
    qsort(items, k, sizeof(char *), cmp_str);
    int pick = menu("Install a zip", items, k, 0);
    if (pick >= 0) {
        char path[PATH_LEN], name[64];
        snprintf(path, sizeof(path), "%s/%s", ZIPS_DIR, items[pick]);
        name_from_path(items[pick], name, sizeof(name));
        install_zip(path, name);
    }
    free_names(names, n);
}

static void move_mod(int dir) {
    int j = cursor + dir;
    if (modCount == 0 || j < 0 || j >= modCount) return;
    Mod t = mods[cursor]; mods[cursor] = mods[j]; mods[j] = t;
    cursor = j;
    dirty = true;
    ensure_visible();
}

static void act_delete(void) {
    if (modCount == 0) return;
    char msg[200];
    snprintf(msg, sizeof(msg), "\"%s\" will be removed from your SD card. This can't be undone.",
             mods[cursor].name);
    const char *b[] = { "Delete", "Keep" };
    if (dialog("Delete this mod?", msg, b, 2) != 0) return;
    char p[PATH_LEN];
    snprintf(p, sizeof(p), "%s/%s", MODS_DIR, mods[cursor].name);
    progress_begin("Deleting", false);
    progress_draw(mods[cursor].name, -1);
    rm_rf(p);
    if (mods[cursor].enabled) dirty = true;
    memmove(&mods[cursor], &mods[cursor + 1], (modCount - cursor - 1) * sizeof(Mod));
    modCount--;
    if (cursor >= modCount) cursor = modCount ? modCount - 1 : 0;
    ensure_visible();
    save_config();
    toast("Mod deleted", true);
}

static void act_region(void) {
    char lbl[REGION_COUNT][48];
    const char *items[REGION_COUNT];
    for (int r = 0; r < REGION_COUNT; r++) {
        snprintf(lbl[r], sizeof(lbl[r]), "%s%s%s", regions[r].name,
                 regionInstalled[r] ? "  -  installed" : "", r == regionIdx ? "  (current)" : "");
        items[r] = lbl[r];
    }
    int pick = menu("Which game version?", items, REGION_COUNT, regionIdx);
    if (pick >= 0 && pick != regionIdx) {
        regionIdx = pick;
        dirty = true;
        save_config();
    }
}

static void act_more(void) {
    char regionItem[48];
    snprintf(regionItem, sizeof(regionItem), "Game version: %s", regions[regionIdx].name);
    const char *items[] = {
        "Move mod up (X)", "Move mod down (Y)", "Delete this mod",
        "Turn all mods off", "Rescan mods folder", regionItem, "Help", "About",
    };
    switch (menu("More options", items, 8, 0)) {
        case 0: move_mod(-1); break;
        case 1: move_mod(1); break;
        case 2: act_delete(); break;
        case 3:
            for (int i = 0; i < modCount; i++) mods[i].enabled = false;
            dirty = true;
            break;
        case 4: save_config(); load_mods(); ensure_visible(); toast("Mods folder rescanned", true); break;
        case 5: act_region(); break;
        case 6:
            message("How it works",
                    "1. Add mods with Scan QR or Add zip.\n2. Flip the switches to choose mods.\n"
                    "3. Tap Apply.\n4. Start Tomodachi Life!\nLuma's \"Enable game patching\" "
                    "must be on (hold SELECT at boot).");
            break;
        case 7:
            message("TomoMod Manager v" APP_VERSION,
                    "A mod manager for Tomodachi Life.\n\nQR decoding: quirc (ISC license)\n"
                    "Text: Poppins (OFL), icons: DejaVu Sans\nDownloads: libcurl");
            break;
    }
}

/* ================================================================== */

int main(int argc, char **argv) {
    ui_init();
    mkdirs(MODS_DIR);
    mkdirs(ZIPS_DIR);

    detect_regions();
    for (int r = 0; r < REGION_COUNT; r++) if (regionInstalled[r]) { regionIdx = r; break; }
    load_mods();   /* may override regionIdx with the saved choice */
    /* A saved region only counts if that game version is installed.
     * Otherwise use the installed one (old saved names can point to the
     * wrong title folder after the USA/JPN ID fix). */
    if (!regionInstalled[regionIdx])
        for (int r = 0; r < REGION_COUNT; r++) if (regionInstalled[r]) { regionIdx = r; break; }
    save_config();

    bool touching = false, dragging = false;
    int touchStartY = 0, touchStartScroll = 0, pressedBtn = -1;
    touchPosition tp = {0, 0}, last = {0, 0};

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown(), up = hidKeysUp(), held = hidKeysHeld();
        u32 rep = hidKeysDownRepeat();

        /* ---- buttons ---- */
        if (modCount > 0) {
            if (rep & KEY_DOWN) { cursor = (cursor + 1) % modCount; ensure_visible(); }
            if (rep & KEY_UP) { cursor = (cursor + modCount - 1) % modCount; ensure_visible(); }
            if (rep & KEY_RIGHT) { cursor += 4; if (cursor >= modCount) cursor = modCount - 1; ensure_visible(); }
            if (rep & KEY_LEFT) { cursor -= 4; if (cursor < 0) cursor = 0; ensure_visible(); }
            if (down & KEY_A) { mods[cursor].enabled = !mods[cursor].enabled; dirty = true; }
            if (down & KEY_X) move_mod(-1);
            if (down & KEY_Y) move_mod(1);
        }
        if (down & KEY_START) apply_mods();
        if (down & KEY_SELECT) act_more();
        if (down & KEY_R) act_scan();
        if (down & KEY_L) act_add_zip();
        if (down & KEY_B) {
            if (!dirty) break;
            const char *b[] = { "Apply & exit", "Exit", "Cancel" };
            int r = dialog("Apply changes first?",
                           "You changed some mods but haven't applied them yet.", b, 3);
            if (r == 0) { apply_mods(); break; }
            if (r == 1) break;
        }

        /* ---- touch ---- */
        if (down & KEY_TOUCH) {
            hidTouchRead(&tp);
            last = tp;
            touching = true;
            dragging = false;
            touchStartY = tp.py;
            touchStartScroll = scrollY;
            pressedBtn = -1;
            for (int i = 0; i < 4; i++)
                if (in_rect(tp.px, tp.py, 6 + i * (BTN_W + 4), BAR_Y, BTN_W, BTN_H)) pressedBtn = i;
        } else if ((held & KEY_TOUCH) && touching) {
            hidTouchRead(&tp);
            last = tp;
            if (touchStartY >= LIST_Y && touchStartY < LIST_Y + LIST_H) {
                if (abs(tp.py - touchStartY) > 6) dragging = true;
                if (dragging) {
                    scrollY = touchStartScroll - (tp.py - touchStartY);
                    int maxS = modCount * ROW_H - LIST_H;
                    if (maxS < 0) maxS = 0;
                    if (scrollY < 0) scrollY = 0;
                    if (scrollY > maxS) scrollY = maxS;
                }
            }
            if (pressedBtn >= 0 &&
                !in_rect(tp.px, tp.py, 6 + pressedBtn * (BTN_W + 4), BAR_Y, BTN_W, BTN_H))
                pressedBtn = -1;
        }
        if ((up & KEY_TOUCH) && touching) {
            touching = false;
            int btn = pressedBtn;
            pressedBtn = -1;
            if (!dragging && last.py >= LIST_Y && last.py < LIST_Y + LIST_H) {
                int row = (last.py - LIST_Y + scrollY) / ROW_H;
                if (row >= 0 && row < modCount) {
                    cursor = row;
                    if (last.px >= 240) {          /* tapped the switch */
                        mods[row].enabled = !mods[row].enabled;
                        dirty = true;
                    }
                }
            }
            switch (btn) {
                case 0: act_scan(); break;
                case 1: act_add_zip(); break;
                case 2: apply_mods(); break;
                case 3: act_more(); break;
            }
        }

        draw_main(pressedBtn);
        ui_present();
    }

    save_config();
    net_exit();
    ui_exit();
    return 0;
}
