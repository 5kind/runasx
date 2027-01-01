/* Host unit tests for pure parsing / identity / CLI / environment-plan logic. */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "aid.h"
#include "cli.h"
#include "envplan.h"
#include "groups.h"
#include "identity.h"
#include "packages.h"
#include "util.h"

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

static void check_str(const char *got, const char *exp, int line) {
    g_checks++;
    if (!got || strcmp(got, exp) != 0) {
        g_fails++;
        fprintf(stderr, "FAIL line %d: got '%s', expected '%s'\n", line, got ? got : "(null)", exp);
    }
}

static void check_gids(const gid_list_t *list, const gid_t *exp, size_t n, int line) {
    g_checks++;
    int ok = list->count == n;
    for (size_t i = 0; ok && i < n; i++) {
        ok = list->items[i] == exp[i];
    }
    if (!ok) {
        g_fails++;
        fprintf(stderr, "FAIL line %d: gid list mismatch, got [", line);
        for (size_t i = 0; i < list->count; i++) {
            fprintf(stderr, "%s%u", i ? "," : "", (unsigned)list->items[i]);
        }
        fprintf(stderr, "]\n");
    }
}

/* ------------------------------------------------------------------ */
/* T2.1 packages.list parsing                                          */
/* ------------------------------------------------------------------ */

static int write_file(const char *path, const char *content) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return -1;
    }
    fputs(content, fp);
    fclose(fp);
    return 0;
}

static void test_packages_parse_line(void) {
    char *err = NULL;
    package_info_t p;

    package_info_init(&p);
    CHECK(package_parse_line("com.example.app 10123 0 /data/user/0/com.example.app "
                             "default:targetSdkVersion=28 3003,1028 0 34 1 "
                             "/data/app/~~abc/com.example.app-def/lib/arm\n",
                             &p, &err) == 0);
    CHECK(err == NULL);
    check_str(p.name, "com.example.app", __LINE__);
    CHECK(p.uid_field == 10123);
    check_str(p.data_dir, "/data/user/0/com.example.app", __LINE__);
    check_str(p.seinfo, "default:targetSdkVersion=28", __LINE__);
    {
        const gid_t exp[] = {3003, 1028};
        g_checks++;
        int ok = p.ngids == 2 && p.gids[0] == exp[0] && p.gids[1] == exp[1];
        CHECK(ok);
    }
    check_str(p.native_lib_dir, "/data/app/~~abc/com.example.app-def/lib/arm", __LINE__);
    package_info_free(&p);

    /* none gids, no /lib/ path */
    package_info_init(&p);
    err = NULL;
    CHECK(package_parse_line("com.nolib 10050 1 /data/user/0/com.nolib default none 0 1 1",
                             &p, &err) == 0);
    CHECK(p.ngids == 0);
    CHECK(p.native_lib_dir == NULL);
    check_str(p.data_dir, "/data/user/0/com.nolib", __LINE__);
    package_info_free(&p);

    /* device-form line: numeric flags ignored, installer token ignored */
    package_info_init(&p);
    err = NULL;
    CHECK(package_parse_line("com.example.app 10242 0 /data/user/0/com.example.app "
                             "default:targetSdkVersion=28 3003 0 1002 1 com.example.installer",
                             &p, &err) == 0);
    CHECK(p.ngids == 1 && p.gids[0] == 3003);
    CHECK(p.native_lib_dir == NULL);
    package_info_free(&p);

    /* first /lib/ absolute token wins; later ones ignored */
    package_info_init(&p);
    err = NULL;
    CHECK(package_parse_line("p.one 10001 0 /d default none 0 /data/a/lib/arm /data/b/lib/x",
                             &p, &err) == 0);
    check_str(p.native_lib_dir, "/data/a/lib/arm", __LINE__);
    package_info_free(&p);

    /* relative lib token is not nativeLibraryDir */
    package_info_init(&p);
    err = NULL;
    CHECK(package_parse_line("p.two 10002 0 /d default none 0 foo/lib/arm", &p, &err) == 0);
    CHECK(p.native_lib_dir == NULL);
    package_info_free(&p);

    /* fewer than 5 fields */
    package_info_init(&p);
    err = NULL;
    CHECK(package_parse_line("short 10001 0 /data", &p, &err) == -1);
    CHECK(err != NULL);
    free(err);
    package_info_free(&p);

    /* malformed uid */
    package_info_init(&p);
    err = NULL;
    CHECK(package_parse_line("p.bad 12x 0 /d s none", &p, &err) == -1);
    CHECK(err != NULL);
    free(err);
    package_info_free(&p);

    /* malformed gids */
    package_info_init(&p);
    err = NULL;
    CHECK(package_parse_line("p.bad 10001 0 /d s 3003,", &p, &err) == -1);
    CHECK(err != NULL);
    free(err);
    package_info_free(&p);

    package_info_init(&p);
    err = NULL;
    CHECK(package_parse_line("p.bad 10001 0 /d s abc", &p, &err) == -1);
    CHECK(err != NULL);
    free(err);
    package_info_free(&p);

    package_info_init(&p);
    err = NULL;
    CHECK(package_parse_line("p.bad 10001 0 /d s 4294967296", &p, &err) == -1);
    CHECK(err != NULL);
    free(err);
    package_info_free(&p);
}

static void test_packages_load(void) {
    char path[] = "/tmp/runasx_pkgs_XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd < 0) {
        return;
    }
    close(fd);
    CHECK(write_file(path,
                     "com.other 10001 0 /data/user/0/com.other default none 0 1 1\n"
                     "com.foo.bar 10002 0 /data/user/0/com.foo.bar default none 0 1 1\n"
                     "dup.pkg 10003 0 /data/user/0/dup.pkg default none 0 1 1\n"
                     "dup.pkg 10004 0 /data/user/0/dup.pkg default none 0 1 1\n"
                     "com.foo 10005 0 /data/user/0/com.foo default 3003 0 1 1\n") == 0);

    char *err = NULL;
    package_info_t p;
    package_info_init(&p);
    CHECK(package_load(path, "com.foo", &p, &err) == 0);
    CHECK(p.uid_field == 10005);
    CHECK(p.ngids == 1 && p.gids[0] == 3003);
    package_info_free(&p);

    /* exact package boundary: "com.foo" must not match "com.foo.bar" line */
    package_info_init(&p);
    err = NULL;
    CHECK(package_load(path, "com.foo.b", &p, &err) == -1);
    CHECK(err != NULL && strstr(err, "package not found") != NULL);
    free(err);
    package_info_free(&p);

    /* duplicate package: first line wins */
    package_info_init(&p);
    err = NULL;
    CHECK(package_load(path, "dup.pkg", &p, &err) == 0);
    CHECK(p.uid_field == 10003);
    package_info_free(&p);

    /* missing package */
    package_info_init(&p);
    err = NULL;
    CHECK(package_load(path, "no.such.pkg", &p, &err) == -1);
    CHECK(err != NULL && strstr(err, "package not found") != NULL);
    free(err);
    package_info_free(&p);

    /* unreadable path */
    package_info_init(&p);
    err = NULL;
    CHECK(package_load("/nonexistent/packages.list", "com.foo", &p, &err) == -1);
    CHECK(err != NULL && strstr(err, "cannot open") != NULL);
    free(err);
    package_info_free(&p);

    /* malformed target line -> error */
    CHECK(write_file(path, "bad.line 10001\n") == 0);
    package_info_init(&p);
    err = NULL;
    CHECK(package_load(path, "bad.line", &p, &err) == -1);
    CHECK(err != NULL);
    free(err);
    package_info_free(&p);

    unlink(path);
}

/* ------------------------------------------------------------------ */
/* T2.2 UID/GID + T2.3 groups                                          */
/* ------------------------------------------------------------------ */

static void make_pkg(package_info_t *p, const char *line) {
    char *err = NULL;
    package_info_init(p);
    if (package_parse_line(line, p, &err) != 0) {
        fprintf(stderr, "internal: failed to parse test line: %s\n", err ? err : "?");
        free(err);
        exit(1);
    }
}

static void test_identity_basic(void) {
    package_info_t p;
    identity_t id;
    char *err = NULL;

    make_pkg(&p, "com.app 10242 0 /data/user/0/com.app default 3003,1002 0 34 1");

    /* normal app, user 0 */
    CHECK(identity_compute_basic(&p, 0, &id, &err) == 0);
    CHECK(id.app_id == 10242);
    CHECK(id.is_app == 1);
    CHECK(id.effective_user_id == 0);
    CHECK(id.final_uid == 10242);
    CHECK(id.final_gid == 10242);
    check_str(id.pkg_name, "com.app", __LINE__);
    check_str(id.seinfo, "default", __LINE__);
    check_str(id.data_dir, "/data/user/0/com.app", __LINE__);
    identity_free(&id);

    /* normal app, user 10 */
    CHECK(identity_compute_basic(&p, 10, &id, &err) == 0);
    CHECK(id.effective_user_id == 10);
    CHECK(id.final_uid == 1010242u);
    CHECK(id.final_gid == 1010242u);
    identity_free(&id);

    /* boundaries: 10000 and 19999 are apps */
    make_pkg(&p, "com.lo 10000 0 /d s none");
    CHECK(identity_compute_basic(&p, 0, &id, &err) == 0);
    CHECK(id.is_app == 1 && id.final_uid == 10000);
    identity_free(&id);
    package_info_free(&p);

    make_pkg(&p, "com.hi 19999 0 /d s none");
    CHECK(identity_compute_basic(&p, 0, &id, &err) == 0);
    CHECK(id.is_app == 1 && id.final_uid == 19999);
    identity_free(&id);
    package_info_free(&p);

    /* user range boundary: 42949 ok, 42950 overflow */
    make_pkg(&p, "com.app 10242 0 /data/user/0/com.app default none");
    CHECK(identity_compute_basic(&p, 42949u, &id, &err) == 0);
    CHECK(id.final_uid == 4294910242u);
    CHECK(id.final_gid == 4294910242u);
    identity_free(&id);

    err = NULL;
    CHECK(identity_compute_basic(&p, 42950u, &id, &err) == -1);
    CHECK(err != NULL);
    free(err);
    err = NULL;

    /* user id larger than uint32 */
    CHECK(identity_compute_basic(&p, 4294967296ULL, &id, &err) == -1);
    CHECK(err != NULL);
    free(err);
    package_info_free(&p);

    /* system shared uid: ignores --user entirely */
    make_pkg(&p, "com.android.shell 2000 0 /data/user_de/0/com.android.shell "
                 "platform:privapp:targetSdkVersion=34 3003,1002 none 0 34 1 @system");
    CHECK(identity_compute_basic(&p, 10, &id, &err) == 0);
    CHECK(id.app_id == 2000);
    CHECK(id.is_app == 0);
    CHECK(id.effective_user_id == 0);
    CHECK(id.final_uid == 2000);
    CHECK(id.final_gid == 2000);
    identity_free(&id);
    package_info_free(&p);

    /* appId > 19999 (isolated / sdk sandbox): system-level branch */
    make_pkg(&p, "com.sandbox 20123 0 /data/user/0/com.sandbox default 3003");
    CHECK(identity_compute_basic(&p, 10, &id, &err) == 0);
    CHECK(id.app_id == 20123);
    CHECK(id.is_app == 0);
    CHECK(id.effective_user_id == 0);
    CHECK(id.final_uid == 20123);
    CHECK(id.final_gid == 20123);
    identity_free(&id);
    package_info_free(&p);

    make_pkg(&p, "com.isolated 99001 0 /data/user/0/com.isolated default none");
    CHECK(identity_compute_basic(&p, 10, &id, &err) == 0);
    CHECK(id.is_app == 0 && id.final_uid == 99001 && id.effective_user_id == 0);
    identity_free(&id);
    package_info_free(&p);

    /* uid < 10000, user 0 */
    make_pkg(&p, "android 1000 0 /data/system default none");
    CHECK(identity_compute_basic(&p, 0, &id, &err) == 0);
    CHECK(id.is_app == 0 && id.final_uid == 1000 && id.effective_user_id == 0);
    identity_free(&id);
    package_info_free(&p);
}

static void test_identity_groups(void) {
    package_info_t p;
    identity_t id;
    char *err = NULL;

    /* default append for normal app user 0 */
    make_pkg(&p, "com.app 10242 0 /data/user/0/com.app default 3003,1002,3003");
    CHECK(identity_compute_basic(&p, 0, &id, &err) == 0);
    CHECK(identity_resolve_groups(&id, NULL, 0, &err) == GROUPS_OK);
    {
        const gid_t exp[] = {3003, 1002, 9997, 20242, 50242};
        check_gids(&id.gids, exp, 5, __LINE__);
    }
    identity_free(&id);

    /* user 10: user offset for EVERYBODY and cache, no offset for shared */
    CHECK(identity_compute_basic(&p, 10, &id, &err) == 0);
    CHECK(identity_resolve_groups(&id, NULL, 0, &err) == GROUPS_OK);
    {
        const gid_t exp[] = {3003, 1002, 1009997, 1020242, 50242};
        check_gids(&id.gids, exp, 5, __LINE__);
    }
    identity_free(&id);

    /* custom append with dedupe keep-order */
    CHECK(identity_compute_basic(&p, 0, &id, &err) == 0);
    CHECK(identity_resolve_groups(&id, "50242,1000,root,3003", 0, &err) == GROUPS_OK);
    {
        const gid_t exp[] = {3003, 1002, 9997, 20242, 50242, 1000, 0};
        check_gids(&id.gids, exp, 7, __LINE__);
    }
    identity_free(&id);

    /* replace groups: inherent dropped, custom only (dedupe) */
    CHECK(identity_compute_basic(&p, 0, &id, &err) == 0);
    CHECK(identity_resolve_groups(&id, "1000,1000,bluetooth", 1, &err) == GROUPS_OK);
    {
        const gid_t exp[] = {1000, 1002};
        check_gids(&id.gids, exp, 2, __LINE__);
    }
    identity_free(&id);

    /* replace groups with no --groups: empty set allowed */
    CHECK(identity_compute_basic(&p, 0, &id, &err) == 0);
    CHECK(identity_resolve_groups(&id, NULL, 1, &err) == GROUPS_OK);
    CHECK(id.gids.count == 0);
    identity_free(&id);

    /* system entry: file gids + EVERYBODY only, no cache/shared, no offset */
    package_info_free(&p);
    make_pkg(&p, "com.android.shell 2000 0 /d platform 1065,1005,3002");
    CHECK(identity_compute_basic(&p, 10, &id, &err) == 0);
    CHECK(identity_resolve_groups(&id, NULL, 0, &err) == GROUPS_OK);
    {
        const gid_t exp[] = {1065, 1005, 3002, 9997};
        check_gids(&id.gids, exp, 4, __LINE__);
    }
    identity_free(&id);

    /* appId > 19999: no cache/shared derivation */
    package_info_free(&p);
    make_pkg(&p, "com.sandbox 20123 0 /d default 3003");
    CHECK(identity_compute_basic(&p, 10, &id, &err) == 0);
    CHECK(identity_resolve_groups(&id, "1000", 0, &err) == GROUPS_OK);
    {
        const gid_t exp[] = {3003, 9997, 1000};
        check_gids(&id.gids, exp, 3, __LINE__);
    }
    identity_free(&id);

    /* gids "none" -> inherent still EVERYBODY + derived */
    package_info_free(&p);
    make_pkg(&p, "com.none 10005 0 /d default none");
    CHECK(identity_compute_basic(&p, 0, &id, &err) == 0);
    CHECK(identity_resolve_groups(&id, NULL, 0, &err) == GROUPS_OK);
    {
        const gid_t exp[] = {9997, 20005, 50005};
        check_gids(&id.gids, exp, 3, __LINE__);
    }
    identity_free(&id);

    package_info_free(&p);
}

/* ------------------------------------------------------------------ */
/* T2.4 --groups parsing                                               */
/* ------------------------------------------------------------------ */

static void expect_groups_syntax_error(const char *spec) {
    char *err = NULL;
    int rc = groups_spec_validate(spec, &err);
    g_checks++;
    if (rc != GROUPS_ERR_SYNTAX || err == NULL) {
        g_fails++;
        fprintf(stderr, "FAIL: spec '%s' should be a syntax error (rc=%d)\n", spec, rc);
    }
    free(err);
}

static void test_groups_spec(void) {
    char *err = NULL;

    expect_groups_syntax_error("");
    expect_groups_syntax_error(",");
    expect_groups_syntax_error(",1000");
    expect_groups_syntax_error("1000,");
    expect_groups_syntax_error("1000,,2000");
    expect_groups_syntax_error("-5");
    expect_groups_syntax_error("+5");
    expect_groups_syntax_error("1 2");
    expect_groups_syntax_error("foo-bar");
    expect_groups_syntax_error("1foo");
    expect_groups_syntax_error("4294967296");
    expect_groups_syntax_error("99999999999999999999");
    expect_groups_syntax_error("3003, 1000");

    CHECK(groups_spec_validate(NULL, &err) == GROUPS_OK);
    CHECK(groups_spec_validate("1000", &err) == GROUPS_OK);
    CHECK(groups_spec_validate("0,3003", &err) == GROUPS_OK);
    CHECK(groups_spec_validate("root,bluetooth", &err) == GROUPS_OK);
    CHECK(groups_spec_validate("_foo,Bar1", &err) == GROUPS_OK);
    CHECK(groups_spec_validate("4294967295", &err) == GROUPS_OK);
    CHECK(err == NULL);

    gid_list_t out;
    CHECK(groups_spec_resolve("1000,root,bluetooth,4294967295", &out, &err) == GROUPS_OK);
    {
        const gid_t exp[] = {1000, 0, 1002, 4294967295u};
        check_gids(&out, exp, 4, __LINE__);
    }
    gid_list_free(&out);

    CHECK(groups_spec_resolve(NULL, &out, &err) == GROUPS_OK);
    CHECK(out.count == 0);
    gid_list_free(&out);

    /* unknown names resolve to GROUPS_ERR_UNKNOWN (exit 1 at runtime) */
    err = NULL;
    CHECK(groups_spec_resolve("1000,no_such_group", &out, &err) == GROUPS_ERR_UNKNOWN);
    CHECK(err != NULL && strstr(err, "no_such_group") != NULL);
    free(err);
    gid_list_free(&out);

    /* syntax error through resolve returns GROUPS_ERR_SYNTAX */
    err = NULL;
    CHECK(groups_spec_resolve("1000,", &out, &err) == GROUPS_ERR_SYNTAX);
    CHECK(err != NULL);
    free(err);
    gid_list_free(&out);

    /* AOSP legacy aliases from android_filesystem_config.h */
    uint32_t gid = 0;
    CHECK(aid_lookup_gid("mediacodec", &gid) == 0 && gid == 1046);
    CHECK(aid_lookup_gid("mediaex", &gid) == 0 && gid == 1040);
    CHECK(aid_lookup_gid("mediadrm", &gid) == 0 && gid == 1031);
    CHECK(aid_lookup_gid("everybody", &gid) == 0 && gid == 9997);
    CHECK(aid_lookup_gid("inet", &gid) == 0 && gid == 3003);
    CHECK(aid_lookup_gid("no_such_group", &gid) == -1);
    CHECK(aid_lookup_gid("Root", &gid) == -1);
    CHECK(aid_lookup_gid("", &gid) == -1);
    CHECK(aid_lookup_gid(NULL, &gid) == -1);
}

/* ------------------------------------------------------------------ */
/* T3.1 CLI parsing                                                    */
/* ------------------------------------------------------------------ */

static int run_cli(char **argv, int argc, cli_opts_t *opts, char **err) {
    return cli_parse(argc, argv, opts, err);
}

#define RUN_CLI_ARR(a, opts, errp) run_cli((a), (int)(sizeof(a) / sizeof((a)[0])), (opts), (errp))

static void check_cmd(const cli_opts_t *o, const char *const *exp, int n, int line) {
    g_checks++;
    int ok = o->cmd_argc == n;
    for (int i = 0; ok && i < n; i++) {
        ok = strcmp(o->cmd_argv[i], exp[i]) == 0;
    }
    if (!ok) {
        g_fails++;
        fprintf(stderr, "FAIL line %d: command mismatch (argc=%d)\n", line, o->cmd_argc);
    }
}

static void expect_cli_err(char **argv, int argc, int line) {
    cli_opts_t o;
    char *err = NULL;
    int rc = run_cli(argv, argc, &o, &err);
    g_checks++;
    if (rc != CLI_ERR || err == NULL) {
        g_fails++;
        fprintf(stderr, "FAIL line %d: expected CLI_ERR, got rc=%d\n", line, rc);
    }
    cli_opts_free(&o);
    free(err);
}

static void test_cli(void) {
    cli_opts_t o;
    char *err = NULL;

    /* no args -> missing package */
    {
        char *a[] = {"runasx"};
        expect_cli_err(a, 1, __LINE__);
    }
    {
        char *a[] = {"runasx", "-v"};
        expect_cli_err(a, 2, __LINE__);
    }
    {
        char *a[] = {"runasx", "-h"};
        CHECK(run_cli(a, 2, &o, &err) == CLI_HELP);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "--help"};
        CHECK(run_cli(a, 2, &o, &err) == CLI_HELP);
        cli_opts_free(&o);
    }
    /* -h short-circuits before command when options still being parsed */
    {
        char *a[] = {"runasx", "-h", "pkg"};
        CHECK(run_cli(a, 3, &o, &err) == CLI_HELP);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "pkg", "-h"};
        CHECK(run_cli(a, 3, &o, &err) == CLI_HELP);
        cli_opts_free(&o);
    }
    /* after entering command, -h belongs to the command */
    {
        char *a[] = {"runasx", "pkg", "ls", "-h"};
        CHECK(run_cli(a, 4, &o, &err) == CLI_OK);
        check_str(o.pkg, "pkg", __LINE__);
        const char *exp[] = {"ls", "-h"};
        check_cmd(&o, exp, 2, __LINE__);
        cli_opts_free(&o);
    }
    /* command -l passthrough */
    {
        char *a[] = {"runasx", "pkg", "ls", "-l"};
        CHECK(run_cli(a, 4, &o, &err) == CLI_OK);
        CHECK(o.login == 0);
        const char *exp[] = {"ls", "-l"};
        check_cmd(&o, exp, 2, __LINE__);
        cli_opts_free(&o);
    }
    /* login equivalents */
    {
        char *a[] = {"runasx", "pkg", "-l"};
        CHECK(run_cli(a, 3, &o, &err) == CLI_OK);
        CHECK(o.login == 1 && o.cmd_argc == 0);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "-l", "pkg"};
        CHECK(run_cli(a, 3, &o, &err) == CLI_OK);
        CHECK(o.login == 1 && o.cmd_argc == 0);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "-", "pkg"};
        CHECK(run_cli(a, 3, &o, &err) == CLI_OK);
        CHECK(o.login == 1);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "-i", "pkg"};
        CHECK(run_cli(a, 3, &o, &err) == CLI_OK);
        CHECK(o.login == 1);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "--login", "pkg"};
        CHECK(run_cli(a, 3, &o, &err) == CLI_OK);
        CHECK(o.login == 1);
        cli_opts_free(&o);
    }
    /* -- semantics */
    {
        char *a[] = {"runasx", "pkg", "--", "-l"};
        CHECK(run_cli(a, 4, &o, &err) == CLI_OK);
        CHECK(o.login == 0);
        const char *exp[] = {"-l"};
        check_cmd(&o, exp, 1, __LINE__);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "--", "pkg", "ls", "-l"};
        CHECK(run_cli(a, 5, &o, &err) == CLI_OK);
        check_str(o.pkg, "pkg", __LINE__);
        const char *exp[] = {"ls", "-l"};
        check_cmd(&o, exp, 2, __LINE__);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "--", "-pkg"};
        CHECK(run_cli(a, 3, &o, &err) == CLI_OK);
        check_str(o.pkg, "-pkg", __LINE__);
        CHECK(o.cmd_argc == 0);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "--"};
        expect_cli_err(a, 2, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--"};
        CHECK(run_cli(a, 3, &o, &err) == CLI_OK);
        CHECK(o.cmd_argc == 0);
        cli_opts_free(&o);
    }
    {
        char *a[] = {"runasx", "--", "pkg", "--", "ls"};
        CHECK(run_cli(a, 5, &o, &err) == CLI_OK);
        check_str(o.pkg, "pkg", __LINE__);
        const char *exp[] = {"--", "ls"};
        check_cmd(&o, exp, 2, __LINE__);
        cli_opts_free(&o);
    }
    /* unsupported forms */
    {
        char *a[] = {"runasx", "pkg", "--user=10"};
        expect_cli_err(a, 3, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "-lv"};
        expect_cli_err(a, 3, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "-x"};
        expect_cli_err(a, 3, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--unknown"};
        expect_cli_err(a, 3, __LINE__);
    }
    /* missing option values */
    {
        char *a[] = {"runasx", "pkg", "--user"};
        expect_cli_err(a, 3, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--groups"};
        expect_cli_err(a, 3, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--home"};
        expect_cli_err(a, 3, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--env"};
        expect_cli_err(a, 3, __LINE__);
    }
    /* invalid option values */
    {
        char *a[] = {"runasx", "pkg", "--user", "abc"};
        expect_cli_err(a, 4, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--user", "-1"};
        expect_cli_err(a, 4, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--user", "10x"};
        expect_cli_err(a, 4, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--user", "99999999999999999999999"};
        expect_cli_err(a, 4, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--groups", ""};
        expect_cli_err(a, 4, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--groups", "1000,"};
        expect_cli_err(a, 4, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--groups", "-5"};
        expect_cli_err(a, 4, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--home", ""};
        expect_cli_err(a, 4, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--env", "NOEQUALS"};
        expect_cli_err(a, 4, __LINE__);
    }
    {
        char *a[] = {"runasx", "pkg", "--env", "=value"};
        expect_cli_err(a, 4, __LINE__);
    }
    /* repeated single-value options: last one wins */
    {
        char *a[] = {"runasx", "--user", "5", "pkg", "--user", "7", "--groups", "1000",
                     "--groups", "2000,root", "--home", "/a", "--home", "/b"};
        CHECK(RUN_CLI_ARR(a, &o, &err) == CLI_OK);
        CHECK(o.user_id == 7);
        check_str(o.groups_spec, "2000,root", __LINE__);
        check_str(o.home, "/b", __LINE__);
        cli_opts_free(&o);
    }
    /* flags and env accumulation */
    {
        char *a[] = {"runasx", "-p", "--replace-groups", "pkg", "--verbose",
                     "--env", "A=1", "--env", "A=2", "--env", "B=3=x"};
        CHECK(RUN_CLI_ARR(a, &o, &err) == CLI_OK);
        CHECK(o.preserve_env == 1);
        CHECK(o.replace_groups == 1);
        CHECK(o.verbose == 1);
        CHECK(o.nenvs == 3);
        check_str(o.envs[0].name, "A", __LINE__);
        check_str(o.envs[0].value, "1", __LINE__);
        check_str(o.envs[1].name, "A", __LINE__);
        check_str(o.envs[1].value, "2", __LINE__);
        check_str(o.envs[2].name, "B", __LINE__);
        check_str(o.envs[2].value, "3=x", __LINE__);
        cli_opts_free(&o);
    }
    /* --env empty value is legal; options after package before command */
    {
        char *a[] = {"runasx", "pkg", "-v", "--env", "EMPTY=", "ls", "-v"};
        CHECK(RUN_CLI_ARR(a, &o, &err) == CLI_OK);
        CHECK(o.verbose == 1);
        CHECK(o.nenvs == 1 && o.envs[0].value[0] == '\0');
        const char *exp[] = {"ls", "-v"};
        check_cmd(&o, exp, 2, __LINE__);
        cli_opts_free(&o);
    }
    /* long forms */
    {
        char *a[] = {"runasx", "--preserve-environment", "--verbose", "pkg"};
        CHECK(run_cli(a, 4, &o, &err) == CLI_OK);
        CHECK(o.preserve_env == 1 && o.verbose == 1);
        cli_opts_free(&o);
    }
    CHECK(err == NULL);
}

/* ------------------------------------------------------------------ */
/* T3.2 environment / shell execution plan                             */
/* ------------------------------------------------------------------ */

static char *make_dir(const char *tag) {
    char tmpl[128];
    snprintf(tmpl, sizeof(tmpl), "/tmp/runasx_%s_XXXXXX", tag);
    char *d = mkdtemp(tmpl);
    if (!d) {
        perror("mkdtemp");
        exit(1);
    }
    return xstrdup(d);
}

static void make_file(const char *path, mode_t mode) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        perror(path);
        exit(1);
    }
    fputs("#!/bin/sh\n", fp);
    fclose(fp);
    if (chmod(path, mode) != 0) {
        perror("chmod");
        exit(1);
    }
}

static void make_exec_file(const char *path) {
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    *slash = '\0';
    for (char *p = dir + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(dir, 0755);
            *p = '/';
        }
    }
    mkdir(dir, 0755);
    make_file(path, 0755);
}

static identity_t make_identity(const char *pkg, const char *data_dir, const char *native,
                                uid_t final_uid, uid_t user_id) {
    identity_t id;
    memset(&id, 0, sizeof(id));
    id.pkg_name = (char *)pkg;
    id.data_dir = (char *)data_dir;
    id.seinfo = (char *)"default";
    id.native_lib_dir = (char *)native;
    id.final_uid = final_uid;
    id.final_gid = (gid_t)final_uid;
    id.effective_user_id = user_id;
    id.is_app = (final_uid % 100000u >= 10000u && final_uid % 100000u <= 19999u);
    static gid_t inherent[1] = {9997};
    id.gids.items = inherent;
    id.gids.count = 1;
    id.gids.cap = 1;
    return id;
}

static void test_is_usable_exec(void) {
    char *d = make_dir("usable");
    char exe[512], noexe[512], dirp[512], owneronly[512], groupexec[512];
    snprintf(exe, sizeof(exe), "%s/exe", d);
    snprintf(noexe, sizeof(noexe), "%s/noexe", d);
    snprintf(dirp, sizeof(dirp), "%s/adir", d);
    snprintf(owneronly, sizeof(owneronly), "%s/owneronly", d);
    snprintf(groupexec, sizeof(groupexec), "%s/groupexec", d);
    make_file(exe, 0755);
    make_file(noexe, 0644);
    mkdir(dirp, 0755);
    make_file(owneronly, 0100);
    make_file(groupexec, 0050);

    struct stat st_exe, st_owner, st_group;
    CHECK(stat(exe, &st_exe) == 0);
    CHECK(stat(owneronly, &st_owner) == 0);
    CHECK(stat(groupexec, &st_group) == 0);
    gid_list_t empty = {0};

    CHECK(runasx_is_usable_exec(exe, 10242, 10242, &empty) == 1);
    CHECK(runasx_is_usable_exec(exe, 0, 0, &empty) == 1);
    CHECK(runasx_is_usable_exec(noexe, 10242, 10242, &empty) == 0);
    CHECK(runasx_is_usable_exec(noexe, 0, 0, &empty) == 0);
    CHECK(runasx_is_usable_exec(dirp, 10242, 10242, &empty) == 0);
    CHECK(runasx_is_usable_exec("relative/exe", 10242, 10242, &empty) == 0);
    CHECK(runasx_is_usable_exec("/nonexistent/exe", 10242, 10242, &empty) == 0);
    CHECK(runasx_is_usable_exec(NULL, 10242, 10242, &empty) == 0);

    /* owner-only exec bit: usable only for the owner (uid 0 uses any-exec-bit) */
    if (st_owner.st_uid != 0) {
        CHECK(runasx_is_usable_exec(owneronly, st_owner.st_uid, 4242, &empty) == 1);
        CHECK(runasx_is_usable_exec(owneronly, st_owner.st_uid + 1, 4242, &empty) == 0);
    } else {
        CHECK(runasx_is_usable_exec(owneronly, 4242, 4242, &empty) == 0);
    }

    /* group-only exec bit: usable when file gid is final gid or in gid list */
    gid_t garr[1] = {(gid_t)st_group.st_gid};
    gid_list_t glist = {garr, 1, 1};
    uid_t other_uid = st_group.st_uid == 4242 ? 4243 : 4242;
    CHECK(runasx_is_usable_exec(groupexec, other_uid, (gid_t)st_group.st_gid, &empty) == 1);
    CHECK(runasx_is_usable_exec(groupexec, other_uid, 4242, &glist) == 1);
    CHECK(runasx_is_usable_exec(groupexec, other_uid, 4242, &empty) == 0);

    unlink(exe);
    unlink(noexe);
    rmdir(dirp);
    unlink(owneronly);
    unlink(groupexec);
    rmdir(d);
    free(d);
}

static void test_derive_home(void) {
    char *h;
    identity_t id = make_identity("com.example.app", "/data/user/0/com.example.app", NULL, 10242, 0);
    h = runasx_derive_final_home(&id, NULL);
    check_str(h, "/data/data/com.example.app", __LINE__);
    free(h);
    h = runasx_derive_final_home(&id, "/custom/home");
    check_str(h, "/custom/home", __LINE__);
    free(h);

    /* user 10: /data/user/10/<pkg> does not exist on the host -> fallback */
    id = make_identity("com.example.app", "/data/user/10/com.example.app", NULL, 1010242, 10);
    if (access("/data/user/10/com.example.app", F_OK) != 0) {
        h = runasx_derive_final_home(&id, NULL);
        check_str(h, "/data/data/com.example.app", __LINE__);
        free(h);
    }
    /* system entry: effectiveUserId 0 -> /data/data/<pkg> */
    id = make_identity("com.android.shell", "/data/user_de/0/com.android.shell", NULL, 2000, 0);
    h = runasx_derive_final_home(&id, NULL);
    check_str(h, "/data/data/com.android.shell", __LINE__);
    free(h);
}

static void test_select_shell(void) {
    char *root = make_dir("root");
    char p_bash[512], p_zsh[512], p_sh[512];
    snprintf(p_bash, sizeof(p_bash), "%s/files/usr/bin/bash", root);
    snprintf(p_zsh, sizeof(p_zsh), "%s/files/usr/bin/zsh", root);
    snprintf(p_sh, sizeof(p_sh), "%s/bin/sh", root);
    gid_list_t empty = {0};

    /* empty root: only /system/bin/sh fallback (absent in the builder image) */
    {
        int sys_sh = access("/system/bin/sh", F_OK) == 0;
        char *s = runasx_select_shell(root, NULL, 10242, 10242, &empty);
        if (sys_sh) {
            check_str(s, "/system/bin/sh", __LINE__);
        } else {
            CHECK(s == NULL);
        }
        free(s);
    }

    /* all three candidates, order: bash > zsh > bin/sh */
    make_exec_file(p_bash);
    make_exec_file(p_zsh);
    make_exec_file(p_sh);
    char *s = runasx_select_shell(root, NULL, 10242, 10242, &empty);
    check_str(s, p_bash, __LINE__);
    free(s);

    /* caller $SHELL wins when usable */
    s = runasx_select_shell(root, "/bin/sh", 10242, 10242, &empty);
    if (access("/bin/sh", X_OK) == 0) {
        check_str(s, "/bin/sh", __LINE__);
    } else {
        check_str(s, p_bash, __LINE__);
    }
    free(s);

    /* unusable caller $SHELL is skipped */
    s = runasx_select_shell(root, "/nonexistent/shell", 10242, 10242, &empty);
    check_str(s, p_bash, __LINE__);
    free(s);
    s = runasx_select_shell(root, "relative/shell", 10242, 10242, &empty);
    check_str(s, p_bash, __LINE__);
    free(s);

    /* non-executable bash skipped */
    make_file(p_bash, 0644);
    s = runasx_select_shell(root, NULL, 10242, 10242, &empty);
    check_str(s, p_zsh, __LINE__);
    free(s);

    /* remove zsh -> bin/sh */
    unlink(p_zsh);
    s = runasx_select_shell(root, NULL, 10242, 10242, &empty);
    check_str(s, p_sh, __LINE__);
    free(s);

    /* bin/sh replaced by a directory -> skipped */
    unlink(p_sh);
    mkdir(p_sh, 0755);
    s = runasx_select_shell(root, NULL, 10242, 10242, &empty);
    if (access("/system/bin/sh", F_OK) != 0) {
        CHECK(s == NULL);
    }
    free(s);

    rmdir(p_sh);
    unlink(p_bash);
    unlink(p_zsh);
    rmdir(root);
    free(root);
}

static int env_has(const env_vec_t *v, const char *name, const char *value) {
    const char *got = env_vec_get(v, name);
    return got && strcmp(got, value) == 0;
}

static void set_cli_envs(cli_opts_t *cli, const cli_env_pair_t *src, size_t n) {
    cli->envs = xcalloc(n, sizeof(*cli->envs));
    cli->nenvs = n;
    for (size_t i = 0; i < n; i++) {
        cli->envs[i].name = xstrdup(src[i].name);
        cli->envs[i].value = xstrdup(src[i].value);
    }
}

static void test_build_env_nonlogin(void) {
    char *native = "/data/app/~~x/com.example.app-1/lib/arm64";
    identity_t id = make_identity("com.example.app", "/data/user/0/com.example.app", native, 10242, 0);
    char *caller[] = {"HOME=/root", "PATH=/usr/bin:/bin", "LD_PRELOAD=/tmp/x.so",
                      "SHELL=/bin/sh", "FOO=bar", NULL};
    cli_opts_t cli;
    exec_env_t plan;
    char *err = NULL;

    /* non-login with command: only LD_LIBRARY_PATH added */
    cli_opts_init(&cli);
    cli.cmd_argc = 1;
    char *cmd[] = {"id", NULL};
    cli.cmd_argv = cmd;
    CHECK(build_exec_env(&id, &cli, caller, &plan, &err) == 0);
    CHECK(env_has(&plan.env, "LD_LIBRARY_PATH", native));
    CHECK(env_has(&plan.env, "HOME", "/root"));
    CHECK(env_has(&plan.env, "PATH", "/usr/bin:/bin"));
    CHECK(env_has(&plan.env, "LD_PRELOAD", "/tmp/x.so"));
    CHECK(env_has(&plan.env, "SHELL", "/bin/sh"));
    CHECK(env_has(&plan.env, "FOO", "bar"));
    CHECK(plan.final_home == NULL);
    CHECK(plan.shell_path == NULL);
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* non-login with command, no nativeLibraryDir: environment untouched */
    id.native_lib_dir = NULL;
    cli_opts_init(&cli);
    cli.cmd_argc = 1;
    cli.cmd_argv = cmd;
    CHECK(build_exec_env(&id, &cli, caller, &plan, &err) == 0);
    CHECK(env_vec_get(&plan.env, "LD_LIBRARY_PATH") == NULL);
    CHECK(env_has(&plan.env, "HOME", "/root"));
    CHECK(env_has(&plan.env, "PATH", "/usr/bin:/bin"));
    CHECK(env_has(&plan.env, "LD_PRELOAD", "/tmp/x.so"));
    CHECK(env_has(&plan.env, "SHELL", "/bin/sh"));
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* non-login no command: shell selected from dataDir root, SHELL written */
    char *data_dir = make_dir("data");
    char shell_path[512];
    snprintf(shell_path, sizeof(shell_path), "%s/files/usr/bin/bash", data_dir);
    make_exec_file(shell_path);
    identity_t id2 = make_identity("com.example.app", data_dir, native, 10242, 0);
    char *caller_noshell[] = {"HOME=/root", "PATH=/usr/bin:/bin", "LD_PRELOAD=/tmp/x.so", NULL};
    cli_opts_init(&cli);
    cli.cmd_argc = 0;
    CHECK(build_exec_env(&id2, &cli, caller_noshell, &plan, &err) == 0);
    check_str(plan.shell_path, shell_path, __LINE__);
    CHECK(env_has(&plan.env, "SHELL", shell_path));
    CHECK(env_has(&plan.env, "HOME", "/root"));
    CHECK(env_has(&plan.env, "PATH", "/usr/bin:/bin"));
    CHECK(env_has(&plan.env, "LD_PRELOAD", "/tmp/x.so"));
    CHECK(env_has(&plan.env, "LD_LIBRARY_PATH", native));
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* non-login no command: caller usable $SHELL wins */
    cli_opts_init(&cli);
    cli.cmd_argc = 0;
    CHECK(build_exec_env(&id2, &cli, caller, &plan, &err) == 0);
    if (access("/bin/sh", X_OK) == 0) {
        check_str(plan.shell_path, "/bin/sh", __LINE__);
        CHECK(env_has(&plan.env, "SHELL", "/bin/sh"));
    }
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* non-login no command with -p: env exactly inherited, shell still chosen */
    cli_opts_init(&cli);
    cli.cmd_argc = 0;
    cli.preserve_env = 1;
    CHECK(build_exec_env(&id2, &cli, caller_noshell, &plan, &err) == 0);
    check_str(plan.shell_path, shell_path, __LINE__);
    CHECK(plan.env.count == 3);
    CHECK(env_vec_get(&plan.env, "SHELL") == NULL);
    CHECK(env_vec_get(&plan.env, "LD_LIBRARY_PATH") == NULL);
    CHECK(env_has(&plan.env, "HOME", "/root"));
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* --home on non-login command sets HOME only, no chdir target */
    cli_opts_init(&cli);
    cli.cmd_argc = 1;
    cli.cmd_argv = cmd;
    cli.home = xstrdup("/custom/home");
    CHECK(build_exec_env(&id2, &cli, caller, &plan, &err) == 0);
    CHECK(env_has(&plan.env, "HOME", "/custom/home"));
    CHECK(plan.final_home == NULL);
    exec_env_free(&plan);
    cli_opts_free(&cli);

    unlink(shell_path);
    rmdir(data_dir);
    free(data_dir);
}

static void test_build_env_login(void) {
    char *home = make_dir("home");
    char *native = "/data/app/~~x/com.example.app-1/lib/arm64";
    identity_t id = make_identity("com.example.app", "/data/user/0/com.example.app", native, 10242, 0);
    char *caller[] = {"HOME=/root", "PATH=/usr/bin:/bin", "LD_PRELOAD=/tmp/x.so",
                      "LD_LIBRARY_PATH=/old/lib", "FOO=bar", NULL};
    char *caller_noshell[] = {"HOME=/root", "PATH=/usr/bin:/bin", "LD_PRELOAD=/tmp/x.so", NULL};
    char bash[512];
    snprintf(bash, sizeof(bash), "%s/files/usr/bin/bash", home);
    make_exec_file(bash);

    cli_opts_t cli;
    exec_env_t plan;
    char *err = NULL;
    char *cmd[] = {"env", NULL};

    /* login with command */
    cli_opts_init(&cli);
    cli.login = 1;
    cli.cmd_argc = 1;
    cli.cmd_argv = cmd;
    cli.home = xstrdup(home);
    CHECK(build_exec_env(&id, &cli, caller_noshell, &plan, &err) == 0);
    check_str(plan.final_home, home, __LINE__);
    check_str(plan.shell_path, bash, __LINE__);
    CHECK(env_has(&plan.env, "HOME", home));
    CHECK(env_has(&plan.env, "SHELL", bash));
    char path_exp[1200];
    snprintf(path_exp, sizeof(path_exp), "%s/files/usr/bin:%s/bin:/system/bin:/system/xbin", home, home);
    CHECK(env_has(&plan.env, "PATH", path_exp));
    CHECK(env_vec_get(&plan.env, "LD_PRELOAD") == NULL);
    CHECK(env_has(&plan.env, "LD_LIBRARY_PATH", native));
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* login no command: same env; login argv handled by exec layer */
    cli_opts_init(&cli);
    cli.login = 1;
    cli.cmd_argc = 0;
    cli.home = xstrdup(home);
    CHECK(build_exec_env(&id, &cli, caller_noshell, &plan, &err) == 0);
    check_str(plan.shell_path, bash, __LINE__);
    CHECK(env_has(&plan.env, "SHELL", bash));
    CHECK(env_has(&plan.env, "HOME", home));
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* login without nativeLibraryDir: LD_LIBRARY_PATH inherited value untouched */
    id.native_lib_dir = NULL;
    cli_opts_init(&cli);
    cli.login = 1;
    cli.cmd_argc = 1;
    cli.cmd_argv = cmd;
    cli.home = xstrdup(home);
    CHECK(build_exec_env(&id, &cli, caller, &plan, &err) == 0);
    CHECK(env_vec_get(&plan.env, "LD_PRELOAD") == NULL);
    CHECK(env_has(&plan.env, "LD_LIBRARY_PATH", "/old/lib"));
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* login with command and -p: env is caller copy, only --home/--env apply */
    cli_opts_init(&cli);
    cli.login = 1;
    cli.preserve_env = 1;
    cli.cmd_argc = 1;
    cli.cmd_argv = cmd;
    cli.home = xstrdup(home);
    CHECK(build_exec_env(&id, &cli, caller, &plan, &err) == 0);
    check_str(plan.final_home, home, __LINE__); /* chdir still applies */
    CHECK(plan.shell_path == NULL);
    CHECK(env_has(&plan.env, "HOME", home)); /* --home still applies */
    CHECK(env_has(&plan.env, "PATH", "/usr/bin:/bin"));
    CHECK(env_has(&plan.env, "LD_PRELOAD", "/tmp/x.so"));
    CHECK(env_has(&plan.env, "LD_LIBRARY_PATH", "/old/lib"));
    CHECK(env_vec_get(&plan.env, "SHELL") == NULL);
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* login no command and -p: shell still chosen, env untouched */
    cli_opts_init(&cli);
    cli.login = 1;
    cli.preserve_env = 1;
    cli.cmd_argc = 0;
    cli.home = xstrdup(home);
    CHECK(build_exec_env(&id, &cli, caller_noshell, &plan, &err) == 0);
    check_str(plan.shell_path, bash, __LINE__);
    CHECK(env_vec_get(&plan.env, "SHELL") == NULL);
    CHECK(env_has(&plan.env, "LD_PRELOAD", "/tmp/x.so"));
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* --env applied last: can override PATH/LD_PRELOAD/HOME and same-name later wins */
    cli_opts_init(&cli);
    cli.login = 1;
    cli.cmd_argc = 1;
    cli.cmd_argv = cmd;
    cli.home = xstrdup(home);
    cli_env_pair_t envs[] = {{"PATH", "/custom"}, {"LD_PRELOAD", "/evil.so"},
                             {"HOME", "/envhome"}, {"DUP", "1"}, {"DUP", "2"}};
    set_cli_envs(&cli, envs, 5);
    CHECK(build_exec_env(&id, &cli, caller_noshell, &plan, &err) == 0);
    CHECK(env_has(&plan.env, "PATH", "/custom"));
    CHECK(env_has(&plan.env, "LD_PRELOAD", "/evil.so"));
    CHECK(env_has(&plan.env, "HOME", "/envhome"));
    CHECK(env_has(&plan.env, "DUP", "2"));
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* --env SHELL does not influence shell selection (original SHELL only) */
    char *data_dir = make_dir("datashell");
    char dsh[512];
    snprintf(dsh, sizeof(dsh), "%s/files/usr/bin/bash", data_dir);
    make_exec_file(dsh);
    identity_t id2 = make_identity("com.example.app", data_dir, NULL, 10242, 0);
    cli_opts_init(&cli);
    cli.cmd_argc = 0;
    cli_env_pair_t envs2[] = {{"SHELL", "/evil/shell"}};
    set_cli_envs(&cli, envs2, 1);
    CHECK(build_exec_env(&id2, &cli, caller_noshell, &plan, &err) == 0);
    check_str(plan.shell_path, dsh, __LINE__);
    CHECK(env_has(&plan.env, "SHELL", "/evil/shell"));
    exec_env_free(&plan);
    cli_opts_free(&cli);

    /* login with command, no usable shell anywhere -> error */
    if (access("/system/bin/sh", F_OK) != 0) {
        char *empty_home = make_dir("emptyhome");
        cli_opts_init(&cli);
        cli.login = 1;
        cli.cmd_argc = 1;
        cli.cmd_argv = cmd;
        cli.home = xstrdup(empty_home);
        err = NULL;
        CHECK(build_exec_env(&id2, &cli, caller_noshell, &plan, &err) == -1);
        CHECK(err != NULL && strstr(err, "no usable shell found") != NULL);
        free(err);
        err = NULL;
        cli_opts_free(&cli);
        rmdir(empty_home);
        free(empty_home);
    }

    unlink(dsh);
    rmdir(data_dir);
    free(data_dir);
    unlink(bash);
    rmdir(home);
    free(home);
}

int main(void) {
    test_packages_parse_line();
    test_packages_load();
    test_identity_basic();
    test_identity_groups();
    test_groups_spec();
    test_cli();
    test_is_usable_exec();
    test_derive_home();
    test_select_shell();
    test_build_env_nonlogin();
    test_build_env_login();

    printf("test_unit: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
