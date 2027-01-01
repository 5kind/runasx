#ifndef RUNASX_UTIL_H
#define RUNASX_UTIL_H

#include <stddef.h>
#include <stdint.h>

void *xmalloc(size_t size);
void *xcalloc(size_t n, size_t size);
void *xrealloc(void *ptr, size_t size);
char *xstrdup(const char *s);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void set_error(char **err, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* Accepts only [0-9]+; returns 0 on success, -1 on malformed input or overflow. */
int parse_decimal_u32(const char *s, uint32_t *out);
int parse_decimal_u64(const char *s, uint64_t *out);

#endif /* RUNASX_UTIL_H */
