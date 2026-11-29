#pragma once
#include <stdbool.h>

#define PATH_LEN 1024

/* Called during long operations. Return false to cancel. */
typedef bool (*ProgressFn)(const char *label, float frac);

bool  path_exists(const char *p);
bool  is_dir(const char *p);
void  mkdirs(const char *path);
void  mkdirs_parent(const char *filepath);
char **list_names(const char *path, int *outCount);
void  free_names(char **names, int n);
int   rm_rf(const char *path);
int   count_files(const char *path);
/* copy contents of src into dst; skips top-level info.txt; returns files copied */
int   copy_tree(const char *src, const char *dst, bool topLevel,
                int *done, int total, int *errors, ProgressFn cb);
void  sanitize_name(char *s);
