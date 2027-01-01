#include "report.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <selinux/selinux.h>

static void print_current_line(void) {
    uid_t uid = getuid();
    gid_t gid = getgid();
    int ngroups = getgroups(0, NULL);
    gid_t *groups = NULL;
    int got = -1;
    if (ngroups >= 0) {
        if (ngroups == 0) {
            got = 0;
        } else {
            groups = malloc((size_t)ngroups * sizeof(*groups));
            if (groups) {
                got = getgroups(ngroups, groups);
            }
        }
    }
    char *ctx = NULL;
    if (getcon(&ctx) != 0) {
        ctx = NULL;
    }

    fprintf(stderr, "current: uid=%u gid=%u groups=", (unsigned)uid, (unsigned)gid);
    if (got >= 0) {
        for (int i = 0; i < got; i++) {
            if (i > 0) {
                fputc(',', stderr);
            }
            fprintf(stderr, "%u", (unsigned)groups[i]);
        }
    } else {
        fputc('?', stderr);
    }
    if (ctx) {
        fprintf(stderr, " context=%s\n", ctx);
    } else {
        fprintf(stderr, " context=?\n");
    }
    free(groups);
    if (ctx) {
        freecon(ctx);
    }
}

static void print_context(const report_state_t *st) {
    switch (st->ctx_kind) {
        case CTX_NOT_ATTEMPTED:
            fprintf(stderr, "<构造失败>");
            break;
        case CTX_CONSTRUCT_FAILED:
            fprintf(stderr, "<构造失败: %s>", st->ctx_reason ? st->ctx_reason : "unknown");
            break;
        case CTX_OK:
            fprintf(stderr, "%s", st->ctx ? st->ctx : "");
            break;
    }
}

static void print_target_line(const report_state_t *st) {
    fprintf(stderr, "target: ");
    if (!st->target) {
        fprintf(stderr, "uid=? gid=? groups=? context=");
        print_context(st);
        fprintf(stderr, "\n");
        return;
    }
    fprintf(stderr, "uid=%u gid=%u groups=", (unsigned)st->target->final_uid,
            (unsigned)st->target->final_gid);
    if (st->groups_known) {
        for (size_t i = 0; i < st->target->gids.count; i++) {
            if (i > 0) {
                fputc(',', stderr);
            }
            fprintf(stderr, "%u", (unsigned)st->target->gids.items[i]);
        }
    } else {
        fputc('?', stderr);
    }
    fprintf(stderr, " context=");
    print_context(st);
    fprintf(stderr, "\n");
}

void report_failure(const report_state_t *st, const char *step, const char *reason) {
    fprintf(stderr, "runasx: %s: %s\n", step, reason ? reason : "unknown error");
    print_current_line();
    print_target_line(st);
}

void report_verbose(const report_state_t *st) {
    print_target_line(st);
}
