/* Small software renderer: RGB565 canvases for both screens, blitted
 * (rotated) into the 3DS framebuffers on present. */
#include "ui.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

Canvas top, bot;
static u16 *bgTop, *bgBot;

static void canvas_new(Canvas *c, int w, int h) {
    c->w = w; c->h = h;
    c->px = (u16 *)malloc(w * h * 2);
    canvas_noclip(c);
}

void canvas_clip(Canvas *c, int x, int y, int w, int h) {
    c->cx0 = x < 0 ? 0 : x;
    c->cy0 = y < 0 ? 0 : y;
    c->cx1 = x + w > c->w ? c->w : x + w;
    c->cy1 = y + h > c->h ? c->h : y + h;
}

void canvas_noclip(Canvas *c) { c->cx0 = 0; c->cy0 = 0; c->cx1 = c->w; c->cy1 = c->h; }

void vgrad(Canvas *c, int x, int y, int w, int h, u16 c1, u16 c2) {
    int r1 = c1 >> 11, g1 = (c1 >> 5) & 63, b1 = c1 & 31;
    int r2 = c2 >> 11, g2 = (c2 >> 5) & 63, b2 = c2 & 31;
    for (int j = 0; j < h; j++) {
        int r = r1 + (r2 - r1) * j / (h > 1 ? h - 1 : 1);
        int g = g1 + (g2 - g1) * j / (h > 1 ? h - 1 : 1);
        int b = b1 + (b2 - b1) * j / (h > 1 ? h - 1 : 1);
        fill_rect(c, x, y + j, w, 1, (u16)((r << 11) | (g << 5) | b));
    }
}

void ui_init(void) {
    gfxInitDefault();
    gfxSetScreenFormat(GFX_TOP, GSP_RGB565_OES);
    gfxSetScreenFormat(GFX_BOTTOM, GSP_RGB565_OES);
    gfxSetDoubleBuffering(GFX_TOP, true);
    gfxSetDoubleBuffering(GFX_BOTTOM, true);
    gfxSet3D(false);
    canvas_new(&top, 400, 240);
    canvas_new(&bot, 320, 240);

    bgTop = (u16 *)malloc(400 * 240 * 2);
    bgBot = (u16 *)malloc(320 * 240 * 2);
    vgrad(&top, 0, 0, 400, 240, C_BG1, C_BG2);
    /* soft decorative dots */
    for (int i = 0; i < 9; i++)
        fill_circle(&top, 30 + i * 46, 232 - (i % 3) * 6, 14 + (i % 2) * 6, RGB(255, 222, 196));
    memcpy(bgTop, top.px, 400 * 240 * 2);
    vgrad(&bot, 0, 0, 320, 240, C_BG1, C_BG2);
    memcpy(bgBot, bot.px, 320 * 240 * 2);
}

void ui_exit(void) {
    free(top.px); free(bot.px); free(bgTop); free(bgBot);
    gfxExit();
}

void ui_clear_bg(void) {
    canvas_noclip(&top); canvas_noclip(&bot);
    memcpy(top.px, bgTop, 400 * 240 * 2);
    memcpy(bot.px, bgBot, 320 * 240 * 2);
}

static void present_one(Canvas *c, gfxScreen_t scr) {
    u16 fbw, fbh;
    u16 *fb = (u16 *)gfxGetFramebuffer(scr, GFX_LEFT, &fbw, &fbh);
    /* framebuffer is column-major, 240 px per column, bottom-up */
    for (int x = 0; x < c->w; x++) {
        u16 *col = fb + x * 240 + 239;
        const u16 *src = c->px + x;
        for (int y = 0; y < 240; y++) {
            *col-- = *src;
            src += c->w;
        }
    }
}

void ui_present(void) {
    present_one(&top, GFX_TOP);
    present_one(&bot, GFX_BOTTOM);
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}

/* ------------------------------------------------------------------ */

u16 blend565(u16 d, u16 s, u8 a) {
    if (a == 255) return s;
    if (a == 0) return d;
    u32 dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
    u32 sr = s >> 11, sg = (s >> 5) & 63, sb = s & 31;
    u32 r = dr + (((sr - dr) * a) >> 8);
    u32 g = dg + (((sg - dg) * a) >> 8);
    u32 b = db + (((sb - db) * a) >> 8);
    /* handle negative deltas (unsigned wrap) */
    if (sr < dr) r = dr - (((dr - sr) * a) >> 8);
    if (sg < dg) g = dg - (((dg - sg) * a) >> 8);
    if (sb < db) b = db - (((db - sb) * a) >> 8);
    return (u16)((r << 11) | (g << 5) | b);
}

static inline void plot(Canvas *c, int x, int y, u16 col, u8 a) {
    if (x < c->cx0 || y < c->cy0 || x >= c->cx1 || y >= c->cy1 || a == 0) return;
    u16 *p = &c->px[y * c->w + x];
    *p = blend565(*p, col, a);
}

static void hspan(Canvas *c, int x0, int x1, int y, u16 col, u8 a) {
    if (y < c->cy0 || y >= c->cy1) return;
    if (x0 < c->cx0) x0 = c->cx0;
    if (x1 > c->cx1) x1 = c->cx1;
    if (x0 >= x1) return;
    u16 *p = &c->px[y * c->w + x0];
    if (a == 255) {
        for (int x = x0; x < x1; x++) *p++ = col;
    } else {
        for (int x = x0; x < x1; x++, p++) *p = blend565(*p, col, a);
    }
}

void fill_rect_a(Canvas *c, int x, int y, int w, int h, u16 col, u8 a) {
    for (int j = 0; j < h; j++) hspan(c, x, x + w, y + j, col, a);
}

void fill_rect(Canvas *c, int x, int y, int w, int h, u16 col) {
    fill_rect_a(c, x, y, w, h, col, 255);
}

void fill_rrect_a(Canvas *c, int x, int y, int w, int h, int r, u16 col, u8 alpha) {
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < c->cy0 || py >= c->cy1) continue;
        bool corner = false;
        float dy = 0;
        if (j < r) { dy = r - j - 0.5f; corner = true; }
        else if (j >= h - r) { dy = j - (h - r) + 0.5f; corner = true; }
        if (!corner) { hspan(c, x, x + w, py, col, alpha); continue; }
        hspan(c, x + r, x + w - r, py, col, alpha);
        for (int i = 0; i < r; i++) {
            float dx = r - i - 0.5f;
            float cov = r - sqrtf(dx * dx + dy * dy) + 0.5f;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            u8 a = (u8)(cov * alpha);
            plot(c, x + i, py, col, a);
            plot(c, x + w - 1 - i, py, col, a);
        }
    }
}

void fill_rrect(Canvas *c, int x, int y, int w, int h, int r, u16 col) {
    fill_rrect_a(c, x, y, w, h, r, col, 255);
}

void shadow_rrect(Canvas *c, int x, int y, int w, int h, int r) {
    for (int k = 3; k >= 1; k--)
        fill_rrect_a(c, x - k + 1, y - k + 3, w + 2 * k - 2, h + 2 * k - 2, r + k, C_SHADOW, 12);
}

void card(Canvas *c, int x, int y, int w, int h, int r, u16 col) {
    shadow_rrect(c, x, y, w, h, r);
    fill_rrect(c, x, y, w, h, r, col);
}

void fill_circle(Canvas *c, int cx, int cy, int r, u16 col) {
    for (int dy = -r - 1; dy <= r; dy++) {
        for (int dx = -r - 1; dx <= r; dx++) {
            float fx = dx + 0.5f, fy = dy + 0.5f;
            float cov = r - sqrtf(fx * fx + fy * fy) + 0.5f;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            plot(c, cx + dx, cy + dy, col, (u8)(cov * 255));
        }
    }
}

/* ------------------------------------------------------------------ */
/* text                                                                */

static const Glyph *glyph_for(const Font *f, unsigned char ch) {
    int idx = (int)ch - f->first;
    if (idx < 0 || idx >= f->count) idx = '?' - f->first;
    return &f->g[idx];
}

static void draw_glyph(Canvas *c, const Font *f, const Glyph *g, int x, int y, u16 col) {
    const u8 *b = f->bmp + g->off;
    int gx = x + g->xo, gy = y + g->yo;
    for (int j = 0; j < g->h; j++) {
        int py = gy + j;
        if (py < c->cy0 || py >= c->cy1) { b += g->w; continue; }
        u16 *row = &c->px[py * c->w];
        for (int i = 0; i < g->w; i++) {
            u8 a = *b++;
            int px = gx + i;
            if (!a || px < c->cx0 || px >= c->cx1) continue;
            row[px] = blend565(row[px], col, a);
        }
    }
}

/* Treat each UTF-8 sequence as one '?' so names with accents don't explode. */
#define NEXT_CH(p) do { if ((unsigned char)*(p) >= 0x80) { (p)++; while (((unsigned char)*(p) & 0xC0) == 0x80) (p)++; } else (p)++; } while (0)
static unsigned char cur_ch(const char *p) { return (unsigned char)*p >= 0x80 ? '?' : (unsigned char)*p; }

int text_width(const Font *f, const char *s) {
    int w = 0;
    while (*s) { w += glyph_for(f, cur_ch(s))->adv; NEXT_CH(s); }
    return w;
}

int draw_text(Canvas *c, const Font *f, int x, int y, const char *s, u16 col) {
    int x0 = x;
    while (*s) {
        const Glyph *g = glyph_for(f, cur_ch(s));
        if (g->w) draw_glyph(c, f, g, x, y, col);
        x += g->adv;
        NEXT_CH(s);
    }
    return x - x0;
}

int draw_text_fit(Canvas *c, const Font *f, int x, int y, int maxw, const char *s, u16 col) {
    if (text_width(f, s) <= maxw) return draw_text(c, f, x, y, s, col);
    int dots = text_width(f, "...");
    int w = 0;
    const char *p = s;
    while (*p) {
        int a = glyph_for(f, cur_ch(p))->adv;
        if (w + a + dots > maxw) break;
        const Glyph *g = glyph_for(f, cur_ch(p));
        if (g->w) draw_glyph(c, f, g, x + w, y, col);
        w += a;
        NEXT_CH(p);
    }
    draw_text(c, f, x + w, y, "...", col);
    return w + dots;
}

void draw_text_center(Canvas *c, const Font *f, int cx, int y, const char *s, u16 col) {
    draw_text(c, f, cx - text_width(f, s) / 2, y, s, col);
}

int draw_text_wrap(Canvas *c, const Font *f, int x, int y, int maxw, int maxLines,
                   const char *s, u16 col) {
    char line[256];
    int lines = 0, lh = f->height + 1;
    const char *p = s;
    while (*p && lines < maxLines) {
        if (*p == '\n') { lines++; p++; continue; }   /* blank line */
        const char *q = p, *brk = NULL;
        int w = 0;
        while (*q && *q != '\n') {
            int a = glyph_for(f, cur_ch(q))->adv;
            if (w + a > maxw) break;
            if (*q == ' ') brk = q;
            w += a;
            NEXT_CH(q);
        }
        bool overflow = *q && *q != '\n';
        if (overflow && lines == maxLines - 1) {
            /* last allowed line: rest of the text with an ellipsis */
            int n = 0;
            for (const char *r = p; *r && n < (int)sizeof(line) - 1; r++)
                line[n++] = (*r == '\n') ? ' ' : *r;
            line[n] = '\0';
            draw_text_fit(c, f, x, y + lines * lh, maxw, line, col);
            lines++;
            break;
        }
        const char *end = (overflow && brk) ? brk : q;
        if (end == p) { end = p; NEXT_CH(end); }      /* always make progress */
        int n = end - p;
        if (n > (int)sizeof(line) - 1) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = '\0';
        draw_text(c, f, x, y + lines * lh, line, col);
        lines++;
        p = end;
        if (*p == ' ' || *p == '\n') p++;
    }
    return lines;
}

void draw_icon(Canvas *c, const Font *f, int icon, int x, int y, u16 col) {
    if (icon < 0 || icon >= f->count) return;
    draw_glyph(c, f, &f->g[icon], x, y, col);
}

void draw_icon_center(Canvas *c, const Font *f, int icon, int cx, int cy, u16 col) {
    if (icon < 0 || icon >= f->count) return;
    const Glyph *g = &f->g[icon];
    draw_glyph(c, f, g, cx - g->w / 2 - g->xo, cy - g->h / 2 - g->yo, col);
}

/* ------------------------------------------------------------------ */
/* widgets                                                             */

void draw_toggle(Canvas *c, int x, int y, bool on) {
    fill_rrect(c, x, y, 42, 24, 12, on ? C_TEAL : C_OFF);
    int kx = on ? x + 30 : x + 12;
    fill_circle(c, kx, y + 13, 9, blend565(on ? C_TEAL : C_OFF, C_BLACK, 50));
    fill_circle(c, kx, y + 12, 9, C_WHITE);
    if (on) draw_icon_center(c, &font_icons, ICON_CHECK, kx, y + 12, C_TEAL);
}

void draw_button(Canvas *c, int x, int y, int w, int h, const char *label,
                 u16 bg, u16 fg, bool pressed) {
    if (!pressed) fill_rrect_a(c, x, y + 3, w, h, 12, C_SHADOW, 40);
    int oy = pressed ? 2 : 0;
    fill_rrect(c, x, y + oy, w, h, 12, pressed ? blend565(bg, C_BLACK, 40) : bg);
    draw_text_center(c, &font_bold, x + w / 2, y + oy + (h - font_bold.height) / 2 + 1, label, fg);
}

void draw_keycap(Canvas *c, int x, int y, const char *key, u16 bg) {
    int w = text_width(&font_small, key) + 10;
    if (w < 18) w = 18;
    fill_rrect(c, x, y, w, 17, 8, bg);
    draw_text_center(c, &font_small, x + w / 2, y + 1, key, C_WHITE);
}

void draw_qr_glyph(Canvas *c, int x, int y, int s, u16 col) {
    int u = s / 7;
    if (u < 1) u = 1;
    /* three finder patterns */
    int fpos[3][2] = { {0, 0}, {4, 0}, {0, 4} };
    for (int i = 0; i < 3; i++) {
        int fx = x + fpos[i][0] * u, fy = y + fpos[i][1] * u;
        fill_rect(c, fx, fy, 3 * u, 3 * u, col);
        int in = u / 3 > 0 ? u / 3 : 1;
        fill_rect(c, fx + in, fy + in, 3 * u - 2 * in, 3 * u - 2 * in, C_WHITE);
        fill_rect(c, fx + u, fy + u, u, u, col);
    }
    /* data dots */
    fill_rect(c, x + 4 * u, y + 4 * u, u, u, col);
    fill_rect(c, x + 6 * u, y + 4 * u, u, u, col);
    fill_rect(c, x + 5 * u, y + 5 * u, u, u, col);
    fill_rect(c, x + 4 * u, y + 6 * u, u, u, col);
    fill_rect(c, x + 6 * u, y + 6 * u, u, u, col);
}

void draw_progress(Canvas *c, int x, int y, int w, int h, float frac) {
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    fill_rrect(c, x, y, w, h, h / 2, C_LINE);
    int fw = (int)(w * frac);
    if (fw > h) fill_rrect(c, x, y, fw, h, h / 2, C_TEAL);
}

void blit565(Canvas *c, const u16 *src, int sw, int sh, int x, int y) {
    for (int j = 0; j < sh; j++) {
        int py = y + j;
        if (py < c->cy0 || py >= c->cy1) continue;
        int x0 = x, x1 = x + sw, sx = 0;
        if (x0 < c->cx0) { sx = c->cx0 - x0; x0 = c->cx0; }
        if (x1 > c->cx1) x1 = c->cx1;
        if (x0 >= x1) continue;
        memcpy(&c->px[py * c->w + x0], &src[j * sw + sx], (x1 - x0) * 2);
    }
}
