#include "util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *xmalloc(size_t size) {
    void *p = malloc(size ? size : 1);
    if (!p) {
        fprintf(stderr, "runasx: out of memory\n");
        exit(1);
    }
    return p;
}

void *xcalloc(size_t n, size_t size) {
    void *p = calloc(n ? n : 1, size ? size : 1);
    if (!p) {
        fprintf(stderr, "runasx: out of memory\n");
        exit(1);
    }
    return p;
}

void *xrealloc(void *ptr, size_t size) {
    void *p = realloc(ptr, size ? size : 1);
    if (!p) {
        fprintf(stderr, "runasx: out of memory\n");
        exit(1);
    }
    return p;
}

char *xstrdup(const char *s) {
    char *p = strdup(s ? s : "");
    if (!p) {
        fprintf(stderr, "runasx: out of memory\n");
        exit(1);
    }
    return p;
}

char *xasprintf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *out = NULL;
    int n = vasprintf(&out, fmt, ap);
    va_end(ap);
    if (n < 0 || !out) {
        fprintf(stderr, "runasx: out of memory\n");
        exit(1);
    }
    return out;
}

void set_error(char **err, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *out = NULL;
    int n = vasprintf(&out, fmt, ap);
    va_end(ap);
    if (n < 0 || !out) {
        fprintf(stderr, "runasx: out of memory\n");
        exit(1);
    }
    if (err) {
        free(*err);
        *err = out;
    } else {
        free(out);
    }
}

static int parse_decimal(const char *s, uint64_t max, uint64_t *out) {
    if (!s || s[0] == '\0') {
        return -1;
    }
    uint64_t v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9') {
            return -1;
        }
        uint64_t digit = (uint64_t)(*p - '0');
        if (v > (max - digit) / 10) {
            return -1;
        }
        v = v * 10 + digit;
    }
    if (out) {
        *out = v;
    }
    return 0;
}

int parse_decimal_u32(const char *s, uint32_t *out) {
    uint64_t v = 0;
    if (parse_decimal(s, UINT32_MAX, &v) != 0) {
        return -1;
    }
    if (out) {
        *out = (uint32_t)v;
    }
    return 0;
}

int parse_decimal_u64(const char *s, uint64_t *out) {
    return parse_decimal(s, UINT64_MAX, out);
}
