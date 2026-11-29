/* Minimal ZIP reader (stored + deflate) built on zlib. */
#include "zipx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <zlib.h>

typedef struct {
    char *name;
    unsigned method;
    unsigned long csize, usize, localOff;
} Entry;

static unsigned rd16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned long rd32(const unsigned char *p) {
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static void seterr(char *err, int len, const char *msg) {
    if (err && len) snprintf(err, len, "%s", msg);
}

/* Returns index of "romfs/" segment start (case-insensitive) or -1 */
static int find_seg(const char *name, const char *seg) {
    int sl = strlen(seg);
    for (int i = 0; name[i]; i++) {
        if ((i == 0 || name[i - 1] == '/') && !strncasecmp(name + i, seg, sl))
            return i;
    }
    return -1;
}

static bool is_code_file(const char *base) {
    return !strcasecmp(base, "code.ips") || !strcasecmp(base, "code.bps") ||
           !strcasecmp(base, "exheader.bin") || !strcasecmp(base, "code.bin");
}

static bool junk(const char *name) {
    if (!strncmp(name, "__MACOSX/", 9) || strstr(name, "/__MACOSX/")) return true;
    const char *base = strrchr(name, '/');
    base = base ? base + 1 : name;
    return !strcmp(base, ".DS_Store") || !strcasecmp(base, "Thumbs.db");
}

static bool safe_path(const char *p) {
    if (p[0] == '/') return false;
    for (int i = 0; p[i]; i++)
        if ((i == 0 || p[i - 1] == '/') && p[i] == '.' && p[i + 1] == '.' &&
            (p[i + 2] == '/' || p[i + 2] == '\0'))
            return false;
    return true;
}

static unsigned char inBuf[32 * 1024], outBuf[64 * 1024];

static bool extract_one(FILE *zf, const Entry *e, const char *outPath) {
    unsigned char lh[30];
    if (fseek(zf, e->localOff, SEEK_SET) || fread(lh, 1, 30, zf) != 30) return false;
    if (rd32(lh) != 0x04034b50) return false;
    long dataOff = e->localOff + 30 + rd16(lh + 26) + rd16(lh + 28);
    if (fseek(zf, dataOff, SEEK_SET)) return false;

    mkdirs_parent(outPath);
    FILE *out = fopen(outPath, "wb");
    if (!out) return false;
    bool ok = true;

    if (e->method == 0) {
        unsigned long left = e->csize;
        while (left) {
            size_t want = left > sizeof(outBuf) ? sizeof(outBuf) : left;
            size_t r = fread(outBuf, 1, want, zf);
            if (r != want || fwrite(outBuf, 1, r, out) != r) { ok = false; break; }
            left -= r;
        }
    } else if (e->method == 8) {
        z_stream zs;
        memset(&zs, 0, sizeof(zs));
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) { fclose(out); return false; }
        unsigned long left = e->csize;
        int zr = Z_OK;
        while (zr != Z_STREAM_END) {
            if (zs.avail_in == 0) {
                if (!left) { ok = false; break; }
                size_t want = left > sizeof(inBuf) ? sizeof(inBuf) : left;
                size_t r = fread(inBuf, 1, want, zf);
                if (r != want) { ok = false; break; }
                left -= r;
                zs.next_in = inBuf;
                zs.avail_in = r;
            }
            zs.next_out = outBuf;
            zs.avail_out = sizeof(outBuf);
            zr = inflate(&zs, Z_NO_FLUSH);
            if (zr != Z_OK && zr != Z_STREAM_END) { ok = false; break; }
            size_t have = sizeof(outBuf) - zs.avail_out;
            if (have && fwrite(outBuf, 1, have, out) != have) { ok = false; break; }
        }
        inflateEnd(&zs);
    } else {
        ok = false;
    }
    fclose(out);
    if (!ok) remove(outPath);
    return ok;
}

bool zip_install_mod(const char *zipPath, const char *destDir, ProgressFn cb,
                     char *err, int errLen) {
    FILE *zf = fopen(zipPath, "rb");
    if (!zf) { seterr(err, errLen, "Couldn't open the zip file."); return false; }

    /* --- find end of central directory --- */
    fseek(zf, 0, SEEK_END);
    long size = ftell(zf);
    long scan = size < 66000 ? size : 66000;
    unsigned char *tail = malloc(scan);
    fseek(zf, size - scan, SEEK_SET);
    if (!tail || fread(tail, 1, scan, zf) != (size_t)scan) {
        free(tail); fclose(zf);
        seterr(err, errLen, "Couldn't read the zip file.");
        return false;
    }
    long eocd = -1;
    for (long i = scan - 22; i >= 0; i--)
        if (rd32(tail + i) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) {
        free(tail); fclose(zf);
        seterr(err, errLen, "This isn't a valid .zip file.\n(Was the link a web page instead of a direct download?)");
        return false;
    }
    unsigned count = rd16(tail + eocd + 10);
    unsigned long cdSize = rd32(tail + eocd + 12);
    unsigned long cdOff = rd32(tail + eocd + 16);
    free(tail);
    if (cdOff == 0xFFFFFFFF || count == 0xFFFF) {
        fclose(zf);
        seterr(err, errLen, "ZIP64 archives aren't supported.\nRe-zip the mod with normal settings.");
        return false;
    }

    /* --- read central directory --- */
    unsigned char *cd = malloc(cdSize);
    if (!cd || fseek(zf, cdOff, SEEK_SET) || fread(cd, 1, cdSize, zf) != cdSize) {
        free(cd); fclose(zf);
        seterr(err, errLen, "The zip file looks damaged.");
        return false;
    }
    Entry *ents = calloc(count ? count : 1, sizeof(Entry));
    int n = 0;
    unsigned long p = 0;
    for (unsigned i = 0; i < count && p + 46 <= cdSize; i++) {
        const unsigned char *h = cd + p;
        if (rd32(h) != 0x02014b50) break;
        unsigned nl = rd16(h + 28), xl = rd16(h + 30), cl = rd16(h + 32);
        if (p + 46 + nl > cdSize) break;
        Entry *e = &ents[n];
        e->method = rd16(h + 10);
        e->csize = rd32(h + 20);
        e->usize = rd32(h + 24);
        e->localOff = rd32(h + 42);
        e->name = malloc(nl + 1);
        memcpy(e->name, h + 46, nl);
        e->name[nl] = '\0';
        for (char *c = e->name; *c; c++) if (*c == '\\') *c = '/';
        p += 46 + nl + xl + cl;
        int len = strlen(e->name);
        if (len == 0 || e->name[len - 1] == '/' || junk(e->name) || !safe_path(e->name)) {
            free(e->name);
            continue;
        }
        n++;
    }
    free(cd);

    /* --- work out the layout --- */
    int prefixLen = -1;
    bool intoRomfs = false;
    for (int i = 0; i < n; i++) {
        int k = find_seg(ents[i].name, "romfs/");
        if (k >= 0 && (prefixLen < 0 || k < prefixLen)) prefixLen = k;
    }
    char prefix[512] = "";
    if (prefixLen >= 0) {
        /* use the shortest one as reference */
        for (int i = 0; i < n; i++) {
            int k = find_seg(ents[i].name, "romfs/");
            if (k == prefixLen) { snprintf(prefix, sizeof(prefix), "%.*s", k, ents[i].name); break; }
        }
    } else {
        /* no romfs: maybe a pure code mod */
        for (int i = 0; i < n && prefixLen < 0; i++) {
            const char *base = strrchr(ents[i].name, '/');
            base = base ? base + 1 : ents[i].name;
            if (is_code_file(base)) {
                prefixLen = base - ents[i].name;
                snprintf(prefix, sizeof(prefix), "%.*s", prefixLen, ents[i].name);
            }
        }
        if (prefixLen < 0) {
            /* plain game files: strip a single shared top folder, put in romfs/ */
            intoRomfs = true;
            const char *first = n ? ents[0].name : "";
            const char *slash = strchr(first, '/');
            if (slash) {
                int tl = slash - first + 1;
                bool shared = true;
                for (int i = 0; i < n; i++)
                    if (strncmp(ents[i].name, first, tl)) { shared = false; break; }
                if (shared) snprintf(prefix, sizeof(prefix), "%.*s", tl, first);
            }
        }
    }
    int pl = strlen(prefix);

    /* --- extract --- */
    int done = 0, written = 0, failed = 0;
    char outPath[PATH_LEN];
    bool cancelled = false;
    for (int i = 0; i < n; i++) {
        const char *name = ents[i].name;
        if (strncmp(name, prefix, pl) == 0) {
            const char *rel = name + pl;
            if (*rel) {
                snprintf(outPath, sizeof(outPath), "%s/%s%s", destDir,
                         intoRomfs ? "romfs/" : "", rel);
                if (extract_one(zf, &ents[i], outPath)) written++;
                else failed++;
            }
        }
        done++;
        if (cb && !cb(name, (float)done / n)) { cancelled = true; break; }
    }

    for (int i = 0; i < n; i++) free(ents[i].name);
    free(ents);
    fclose(zf);

    if (cancelled) { seterr(err, errLen, "Cancelled."); return false; }
    if (written == 0) {
        seterr(err, errLen, "No mod files were found in this zip.");
        return false;
    }
    if (failed) {
        char m[96];
        snprintf(m, sizeof(m), "%d file(s) couldn't be extracted\n(unsupported compression?).", failed);
        seterr(err, errLen, m);
        return false;
    }
    return true;
}
