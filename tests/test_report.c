/* Host tests for report.c formatting (SPEC.md §6.1 / §6.4). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "report.h"
#include <selinux/selinux.h>

int stub_getcon_fail = 0;

int getcon(char **con) {
    if (stub_getcon_fail) {
        return -1;
    }
    *con = strdup("u:r:stub:s0");
    return *con ? 0 : -1;
}

void freecon(char *con) {
    free(con);
}

static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        g_checks++;                                                              \
        if (!(cond)) {                                                           \
            g_fails++;                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                        \
    } while (0)

static int g_saved_stderr = -1;
static FILE *g_capture = NULL;

static void begin_capture(void) {
    fflush(stderr);
    g_capture = tmpfile();
    if (!g_capture) {
        perror("tmpfile");
        exit(1);
    }
    g_saved_stderr = dup(STDERR_FILENO);
    dup2(fileno(g_capture), STDERR_FILENO);
}

static char *end_capture(void) {
    fflush(stderr);
    dup2(g_saved_stderr, STDERR_FILENO);
    close(g_saved_stderr);
    g_saved_stderr = -1;
    rewind(g_capture);
    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, g_capture);
    buf[n] = '\0';
    fclose(g_capture);
    g_capture = NULL;
    return strdup(buf);
}

static void expect_streq_impl(const char *got, const char *exp) {
    g_checks++;
    if (strcmp(got, exp) != 0) {
        g_fails++;
        fprintf(stderr, "FAIL:\n--- got ---\n%s--- expected ---\n%s", got, exp);
    }
}
#define expect_streq(got, exp) expect_streq_impl((got), (exp))

/* Checks a line starts with prefix and ends with suffix; returns 1 on match. */
static int line_matches(const char *line, size_t len, const char *prefix, const char *suffix) {
    size_t pl = strlen(prefix);
    size_t sl = strlen(suffix);
    if (len < pl + sl) {
        return 0;
    }
    if (strncmp(line, prefix, pl) != 0) {
        return 0;
    }
    return strncmp(line + len - sl, suffix, sl) == 0;
}

static identity_t make_target(void) {
    identity_t id;
    memset(&id, 0, sizeof(id));
    id.pkg_name = (char *)"com.example.app";
    id.final_uid = 10242;
    id.final_gid = 10242;
    return id;
}

int main(void) {
    /* 1. Pre-target failure: target fields unknown, context not attempted. */
    {
        report_state_t st;
        memset(&st, 0, sizeof(st));
        st.ctx_kind = CTX_NOT_ATTEMPTED;
        stub_getcon_fail = 0;
        begin_capture();
        report_failure(&st, "root check", "must be run as root");
        char *out = end_capture();
        char *nl1 = strchr(out, '\n');
        CHECK(nl1 != NULL);
        if (nl1) {
            *nl1 = '\0';
            expect_streq(out, "runasx: root check: must be run as root");
            char *l2 = nl1 + 1;
            char *nl2 = strchr(l2, '\n');
            CHECK(nl2 != NULL);
            if (nl2) {
                *nl2 = '\0';
                CHECK(line_matches(l2, strlen(l2), "current: uid=", " context=u:r:stub:s0"));
                char *l3 = nl2 + 1;
                expect_streq(l3, "target: uid=? gid=? groups=? context=<构造失败>\n");
            }
        }
        free(out);
    }

    /* 2. Target known, groups unknown (after uid computation, before groups). */
    {
        identity_t id = make_target();
        report_state_t st;
        memset(&st, 0, sizeof(st));
        st.target = &id;
        st.groups_known = 0;
        st.ctx_kind = CTX_NOT_ATTEMPTED;
        stub_getcon_fail = 1; /* current context must print "?" */
        begin_capture();
        report_failure(&st, "parse packages.list", "package not found: x");
        char *out = end_capture();
        char *nl1 = strchr(out, '\n');
        CHECK(nl1 != NULL);
        if (nl1) {
            *nl1 = '\0';
            expect_streq(out, "runasx: parse packages.list: package not found: x");
            char *l2 = nl1 + 1;
            char *nl2 = strchr(l2, '\n');
            CHECK(nl2 != NULL);
            if (nl2) {
                *nl2 = '\0';
                CHECK(line_matches(l2, strlen(l2), "current: uid=", " context=?"));
                expect_streq(nl2 + 1,
                             "target: uid=10242 gid=10242 groups=? context=<构造失败>\n");
            }
        }
        free(out);
        stub_getcon_fail = 0;
    }

    /* 3. Groups known + context construction failed with reason. */
    {
        identity_t id = make_target();
        gid_t gids[] = {3003, 9997, 20242};
        id.gids.items = gids;
        id.gids.count = 3;
        report_state_t st;
        memset(&st, 0, sizeof(st));
        st.target = &id;
        st.groups_known = 1;
        st.ctx_kind = CTX_CONSTRUCT_FAILED;
        st.ctx_reason = (char *)"Invalid argument";
        begin_capture();
        report_failure(&st, "setcontext", "Invalid argument");
        char *out = end_capture();
        char *nl1 = strchr(out, '\n');
        CHECK(nl1 != NULL);
        if (nl1) {
            char *l2 = nl1 + 1;
            char *nl2 = strchr(l2, '\n');
            CHECK(nl2 != NULL);
            if (nl2) {
                expect_streq(nl2 + 1,
                             "target: uid=10242 gid=10242 groups=3003,9997,20242 "
                             "context=<构造失败: Invalid argument>\n");
            }
        }
        free(out);
    }

    /* 4. Context constructed (CTX_OK), setcon failed. */
    {
        identity_t id = make_target();
        gid_t gids[] = {9997};
        id.gids.items = gids;
        id.gids.count = 1;
        report_state_t st;
        memset(&st, 0, sizeof(st));
        st.target = &id;
        st.groups_known = 1;
        st.ctx_kind = CTX_OK;
        st.ctx = (char *)"u:r:untrusted_app_27:s0:c242,c256,c512,c768";
        begin_capture();
        report_failure(&st, "setcontext", "Permission denied");
        char *out = end_capture();
        const char *exp_tail =
            "target: uid=10242 gid=10242 groups=9997 "
            "context=u:r:untrusted_app_27:s0:c242,c256,c512,c768\n";
        CHECK(strstr(out, exp_tail) != NULL);
        const char *exp_head = "runasx: setcontext: Permission denied\n";
        CHECK(strncmp(out, exp_head, strlen(exp_head)) == 0);
        free(out);
    }

    /* 5. Empty group list renders "groups=" with no comma. */
    {
        identity_t id = make_target();
        report_state_t st;
        memset(&st, 0, sizeof(st));
        st.target = &id;
        st.groups_known = 1;
        st.ctx_kind = CTX_OK;
        st.ctx = (char *)"u:r:untrusted_app_27:s0";
        begin_capture();
        report_failure(&st, "exec", "No such file or directory");
        char *out = end_capture();
        CHECK(strstr(out, "target: uid=10242 gid=10242 groups= context=") != NULL);
        free(out);
    }

    /* 6. report_verbose prints only the target line (SPEC §6.4). */
    {
        identity_t id = make_target();
        gid_t gids[] = {3003, 9997, 20242};
        id.gids.items = gids;
        id.gids.count = 3;
        report_state_t st;
        memset(&st, 0, sizeof(st));
        st.target = &id;
        st.groups_known = 1;
        st.ctx_kind = CTX_OK;
        st.ctx = (char *)"u:r:untrusted_app_27:s0:c242,c256,c512,c768";
        begin_capture();
        report_verbose(&st);
        char *out = end_capture();
        expect_streq(out,
                     "target: uid=10242 gid=10242 groups=3003,9997,20242 "
                     "context=u:r:untrusted_app_27:s0:c242,c256,c512,c768\n");
        free(out);
    }

    printf("test_report: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
