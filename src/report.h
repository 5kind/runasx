#ifndef RUNASX_REPORT_H
#define RUNASX_REPORT_H

#include "identity.h"

typedef enum {
    CTX_NOT_ATTEMPTED = 0,
    CTX_CONSTRUCT_FAILED = 1,
    CTX_OK = 2,
} ctx_kind_t;

typedef struct {
    const identity_t *target; /* NULL until known */
    int groups_known;
    ctx_kind_t ctx_kind;
    char *ctx;        /* CTX_OK: actual or constructed context */
    char *ctx_reason; /* CTX_CONSTRUCT_FAILED: reason */
} report_state_t;

/* Prints the three-line failure block per SPEC.md §6.1. */
void report_failure(const report_state_t *st, const char *step, const char *reason);

/* Prints "target: ..." on success for -v (SPEC.md §6.4). */
void report_verbose(const report_state_t *st);

#endif /* RUNASX_REPORT_H */
