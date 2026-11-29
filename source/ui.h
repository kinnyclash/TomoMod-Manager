#pragma once
#include <3ds.h>
#include <stdbool.h>

/* ---------- fonts (baked by tools/gen_fonts.py) ---------- */
typedef struct { u32 off; u8 w, h; s8 xo, yo; u8 adv; } Glyph;
typedef struct {
    const Glyph *g;
    const u8 *bmp;
    u8 first, count, height, ascent;
} Font;

extern const Font font_small, font_body, font_bold, font_title, font_huge;
extern const Font font_icons, font_icons_big;

enum {
    ICON_CHECK, ICON_CROSS, ICON_UP, ICON_DOWN, ICON_PLAY, ICON_GEAR,
    ICON_REFRESH, ICON_NOTE, ICON_STAR, ICON_WARN, ICON_LEFT, ICON_RIGHT
};

/* ---------- canvas ---------- */
typedef struct {
    u16 *px;
    int w, h;
    int cx0, cy0, cx1, cy1;   /* clip rect, exclusive max */
} Canvas;

extern Canvas top, bot;

#define RGB(r, g, b) ((u16)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))

/* Palette - warm, friendly "island" theme */
#define C_BG1       RGB(255, 247, 236)
#define C_BG2       RGB(255, 232, 210)
#define C_ACCENT    RGB(255, 132, 64)
#define C_ACCENT_DK RGB(226, 98, 38)
#define C_TEAL      RGB(42, 182, 166)
#define C_TEAL_DK   RGB(24, 140, 128)
#define C_CARD      RGB(255, 255, 255)
#define C_INK       RGB(64, 44, 36)
#define C_MUTED     RGB(150, 128, 116)
#define C_LINE      RGB(240, 224, 210)
#define C_OFF       RGB(214, 204, 196)
#define C_WARN      RGB(255, 196, 64)
#define C_WARN_BG   RGB(255, 243, 205)
#define C_OK_BG     RGB(220, 246, 238)
#define C_RED       RGB(232, 76, 76)
#define C_WHITE     RGB(255, 255, 255)
#define C_BLACK     RGB(0, 0, 0)
#define C_SHADOW    RGB(120, 70, 40)

void ui_init(void);
void ui_exit(void);
void ui_present(void);
void ui_clear_bg(void);              /* paint both screens with the theme gradient */

void canvas_clip(Canvas *c, int x, int y, int w, int h);
void canvas_noclip(Canvas *c);

u16  blend565(u16 dst, u16 src, u8 a);
void fill_rect(Canvas *c, int x, int y, int w, int h, u16 col);
void fill_rect_a(Canvas *c, int x, int y, int w, int h, u16 col, u8 a);
void fill_rrect(Canvas *c, int x, int y, int w, int h, int r, u16 col);
void fill_rrect_a(Canvas *c, int x, int y, int w, int h, int r, u16 col, u8 a);
void shadow_rrect(Canvas *c, int x, int y, int w, int h, int r);
void card(Canvas *c, int x, int y, int w, int h, int r, u16 col);
void fill_circle(Canvas *c, int cx, int cy, int r, u16 col);
void vgrad(Canvas *c, int x, int y, int w, int h, u16 c1, u16 c2);

int  text_width(const Font *f, const char *s);
int  draw_text(Canvas *c, const Font *f, int x, int y, const char *s, u16 col);
int  draw_text_fit(Canvas *c, const Font *f, int x, int y, int maxw, const char *s, u16 col);
void draw_text_center(Canvas *c, const Font *f, int cx, int y, const char *s, u16 col);
int  draw_text_wrap(Canvas *c, const Font *f, int x, int y, int maxw, int maxLines,
                    const char *s, u16 col);
void draw_icon(Canvas *c, const Font *f, int icon, int x, int y, u16 col);
void draw_icon_center(Canvas *c, const Font *f, int icon, int cx, int cy, u16 col);

/* widgets */
void draw_toggle(Canvas *c, int x, int y, bool on);
void draw_button(Canvas *c, int x, int y, int w, int h, const char *label,
                 u16 bg, u16 fg, bool pressed);
void draw_keycap(Canvas *c, int x, int y, const char *key, u16 bg);
void draw_qr_glyph(Canvas *c, int x, int y, int s, u16 col);
void draw_progress(Canvas *c, int x, int y, int w, int h, float frac);
void blit565(Canvas *c, const u16 *src, int sw, int sh, int x, int y);
