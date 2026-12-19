// What the engine's files in this folder need from Machlator: their log lines and the data built into the library.
// Machlator's own file, under this folder's licence (GPL-3.0, LICENSE).
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// prio as in android/log.h: 4 = info, 5 = warning, 6 = error.
void mlr_fsr4l_log(int prio, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

// A file of data/ by its name, NULL if there is none. Four-byte aligned.
const void *mlr_fsr4l_data(const char *name, size_t *size);

#ifdef __cplusplus
}
#endif
