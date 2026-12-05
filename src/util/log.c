#include "phasmohook/log.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_path[256] = "/tmp/PhasmoHook-vk.log";

void pha_log_init(const char *path) {
    const char *override = getenv("PHA_LOG_PATH");
    if (override != NULL && override[0] != 0) {
        path = override;
    }
    if (path != NULL && path[0] != 0) {
        snprintf(g_path, sizeof(g_path), "%s", path);
    }
}

void pha_log(const char *format, ...) {
    FILE *file = fopen(g_path, "a");
    if (file == NULL) {
        return;
    }
    va_list args;
    va_start(args, format);
    vfprintf(file, format, args);
    va_end(args);
    fputc('\n', file);
    fclose(file);
}
