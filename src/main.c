#include <errno.h>
#include <grp.h>
#include <linux/capability.h>
#include <selinux/android.h>
#include <selinux/selinux.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cli.h"
#include "envplan.h"
#include "exec.h"
#include "identity.h"
#include "packages.h"
#include "report.h"
#include "util.h"

#ifndef CAP_LAST_CAP
#define CAP_LAST_CAP 40
#endif

#define PACKAGES_LIST_PATH "/data/system/packages.list"

extern char **environ;
extern char *runasx_captured_ctx;
extern int runasx_captured_errno;

static void print_usage_error(const char *msg) {
    fprintf(stderr, "runasx: %s\n", msg ? msg : "invalid usage");
    fprintf(stderr, "Usage: runasx <package-name> [options] [--] [command [args...]]\n");
    fprintf(stderr, "Try 'runasx --help' for more information.\n");
}

static void drop_bounding_set(void) {
    for (int cap = 0; cap <= CAP_LAST_CAP; cap++) {
        (void)prctl(PR_CAPBSET_DROP, (unsigned long)cap, 0UL, 0UL, 0UL);
    }
}

int main(int argc, char **argv) {
    cli_opts_t cli;
    char *err = NULL;
    int cr = cli_parse(argc, argv, &cli, &err);
    if (cr == CLI_HELP) {
        cli_print_usage(stdout);
        return 0;
    }
    if (cr == CLI_ERR) {
        print_usage_error(err);
        free(err);
        return 2;
    }

    report_state_t st;
    memset(&st, 0, sizeof(st));
    st.ctx_kind = CTX_NOT_ATTEMPTED;

    /* Step 0: root precheck (SPEC.md §4). */
    if (geteuid() != 0) {
        report_failure(&st, "root check", "must be run as root");
        return 1;
    }

    /* Step 2: packages.list. */
    package_info_t pkg;
    package_info_init(&pkg);
    if (package_load(PACKAGES_LIST_PATH, cli.pkg, &pkg, &err) != 0) {
        report_failure(&st, "parse packages.list", err ? err : "load failed");
        return 1;
    }

    /* Step 3: uid/gid, then resolve and merge groups. */
    identity_t id;
    identity_init(&id);
    if (identity_compute_basic(&pkg, cli.user_id, &id, &err) != 0) {
        print_usage_error(err);
        return 2;
    }
    st.target = &id;
    st.groups_known = 0;

    int gr = identity_resolve_groups(&id, cli.groups_spec, cli.replace_groups, &err);
    if (gr != GROUPS_OK) {
        if (gr == GROUPS_ERR_SYNTAX) {
            print_usage_error(err);
            return 2;
        }
        report_failure(&st, "resolve groups", err ? err : "group resolution failed");
        return 1;
    }
    st.groups_known = 1;

    /* Step 4: supplementary groups before uid switch. */
    if (setgroups(id.gids.count, id.gids.count ? id.gids.items : NULL) != 0) {
        report_failure(&st, "setgroups", strerror(errno));
        return 1;
    }

    /* Step 5: drop capability bounding set, best effort. */
    drop_bounding_set();

    /* Steps 6-7: gid, then uid. */
    if (setresgid(id.final_gid, id.final_gid, id.final_gid) != 0) {
        report_failure(&st, "setresgid", strerror(errno));
        return 1;
    }
    if (setresuid(id.final_uid, id.final_uid, id.final_uid) != 0) {
        report_failure(&st, "setresuid", strerror(errno));
        return 1;
    }

    /* Step 8: SELinux context (construct + setcon inside libselinux). */
    errno = 0;
    int src = selinux_android_setcontext(id.final_uid, false, id.seinfo, id.pkg_name);
    if (src != 0) {
        int e = runasx_captured_ctx ? (runasx_captured_errno ? runasx_captured_errno : errno) : errno;
        if (e == 0) {
            e = EINVAL;
        }
        char *reason = xstrdup(strerror(e));
        if (runasx_captured_ctx) {
            st.ctx_kind = CTX_OK;
            st.ctx = xstrdup(runasx_captured_ctx);
        } else {
            st.ctx_kind = CTX_CONSTRUCT_FAILED;
            st.ctx_reason = xstrdup(reason);
        }
        report_failure(&st, "setcontext", reason);
        return 1;
    }
    if (runasx_captured_ctx) {
        st.ctx_kind = CTX_OK;
        st.ctx = xstrdup(runasx_captured_ctx);
    }

    /* Step 9: read back actual context. */
    char *ctx_str = NULL;
    if (getcon(&ctx_str) != 0) {
        int e = errno ? errno : EINVAL;
        if (st.ctx_kind != CTX_OK) {
            st.ctx_kind = CTX_CONSTRUCT_FAILED;
            st.ctx_reason = xstrdup("getcon failed");
        }
        report_failure(&st, "getcon", strerror(e));
        return 1;
    }
    free(st.ctx);
    st.ctx = xstrdup(ctx_str);
    st.ctx_kind = CTX_OK;
    freecon(ctx_str);

    /* Step 10: build final environment, chdir, exec. */
    exec_env_t plan;
    exec_env_init(&plan);
    if (build_exec_env(&id, &cli, environ, &plan, &err) != 0) {
        report_failure(&st, "exec", err ? err : "no usable shell found");
        return 127;
    }
    if (cli.login && plan.final_home) {
        struct stat sb;
        if (stat(plan.final_home, &sb) == 0 && S_ISDIR(sb.st_mode)) {
            (void)chdir(plan.final_home);
        }
    }
    if (cli.verbose) {
        report_verbose(&st);
    }
    runasx_exec_child(&cli, &id, &plan);
    int e = errno;
    report_failure(&st, "exec", strerror(e ? e : ENOENT));
    return 127;
}
