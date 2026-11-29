#pragma once
#include <stdbool.h>

/* Progress: return false to cancel. total may be 0 if unknown. */
typedef bool (*DlProgressFn)(double now, double total);

bool net_init(void);
void net_exit(void);
bool net_download(const char *url, const char *outPath, DlProgressFn cb,
                  char *err, int errLen);
/* Rewrites share links (Dropbox, Google Drive, GitHub blob) into direct downloads. */
void net_fix_url(const char *in, char *out, int outLen);
