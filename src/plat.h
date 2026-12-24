/* plat.h - the few OS services every other module needs.
 *
 * CLudo uses only the C standard library and what the operating system itself
 * provides (console, sockets, clock). There are no third-party libraries.
 */
#ifndef CLUDO_PLAT_H
#define CLUDO_PLAT_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Monotonic milliseconds. Never goes backwards. */
uint64_t plat_now_ms(void);

void plat_sleep_ms(unsigned ms);

/* Fill buf with OS-quality randomness (falls back to clock mixing). */
void plat_entropy(void *buf, size_t len);

/* Directory for config, saves and stats, without a trailing separator. It is
 * created if missing. $CLUDO_HOME overrides the default location.
 * Returns 0 on success, -1 on failure. */
int plat_data_dir(char *out, size_t cap);

/* Login name, or "Player" when unknown. Always NUL-terminated. */
void plat_username(char *out, size_t cap);

/* All text and paths in CLudo are UTF-8. These do what their namesakes in the
 * C library do, also on Windows, whose own versions expect the code page of
 * the system and cannot reach every folder. */
FILE *plat_fopen(const char *path, const char *mode);
int plat_remove(const char *path);

/* A command line argument as UTF-8. Always NUL-terminated. */
void plat_argument(char *out, size_t cap, const char *arg);

/* Atomically replace dst with src. Returns 0 on success, -1 on failure. */
int plat_replace_file(const char *src, const char *dst);

#endif
