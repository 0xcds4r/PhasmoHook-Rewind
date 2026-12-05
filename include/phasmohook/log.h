// Append-only diagnostics log (/tmp/PhasmoHook-vk.log by default).
#pragma once

// File the log is written to; PHA_LOG_PATH may override it at runtime.
void pha_log_init(const char *path);
void pha_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
