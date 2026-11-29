#pragma once
#include <stdbool.h>
#include "fsutil.h"

/* Extract a mod .zip into destDir (e.g. sdmc:/tomomod/mods/MyMod).
 * The archive layout is normalised so destDir ends up containing
 * romfs/ (and code.ips etc.), however deep they were in the zip. */
bool zip_install_mod(const char *zipPath, const char *destDir, ProgressFn cb,
                     char *err, int errLen);
