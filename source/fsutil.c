#include "fsutil.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

bool path_exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

bool is_dir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

void mkdirs(const char *path) {
    char tmp[PATH_LEN];
    snprintf(tmp, sizeof(tmp), "%s", path);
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

void mkdirs_parent(const char *filepath) {
    char tmp[PATH_LEN];
    snprintf(tmp, sizeof(tmp), "%s", filepath);
    char *slash = strrchr(tmp, '/');
    if (!slash) return;
    *slash = '\0';
    mkdirs(tmp);
}

char **list_names(const char *path, int *outCount) {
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

void free_names(char **names, int n) {
    if (!names) return;
    for (int i = 0; i < n; i++) free(names[i]);
    free(names);
}

int rm_rf(const char *path) {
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

int count_files(const char *path) {
    int n, total = 0;
    char **names = list_names(path, &n);
    char child[PATH_LEN];
    for (int i = 0; i < n; i++) {
        snprintf(child, sizeof(child), "%s/%s", path, names[i]);
        if (is_dir(child)) total += count_files(child);
        else total++;
    }
    free_names(names, n);
    return total;
}

static unsigned char copyBuf[128 * 1024];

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

int copy_tree(const char *src, const char *dst, bool topLevel,
              int *done, int total, int *errors, ProgressFn cb) {
    int n;
    char **names = list_names(src, &n);
    char s[PATH_LEN], d[PATH_LEN];
    for (int i = 0; i < n; i++) {
        if (topLevel && !strcasecmp(names[i], "info.txt")) continue;
        snprintf(s, sizeof(s), "%s/%s", src, names[i]);
        snprintf(d, sizeof(d), "%s/%s", dst, names[i]);
        if (is_dir(s)) {
            mkdir(d, 0777);
            copy_tree(s, d, false, done, total, errors, cb);
        } else {
            if (copy_file(s, d)) (*done)++;
            else (*errors)++;
            if (cb) cb(names[i], total ? (float)*done / total : 0);
        }
    }
    free_names(names, n);
    return *done;
}

void sanitize_name(char *s) {
    /* replace characters FAT can't store, trim spaces/dots */
    for (char *p = s; *p; p++)
        if (strchr("/\\:*?\"<>|", *p) || (unsigned char)*p < 32) *p = '_';
    char *start = s;
    while (*start == ' ' || *start == '.') start++;
    memmove(s, start, strlen(start) + 1);
    int len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '.')) s[--len] = '\0';
    if (len > 60) s[60] = '\0';
    if (!*s) strcpy(s, "New Mod");
}
