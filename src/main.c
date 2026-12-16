/*
 * runasx - root -> app zygote-style identity switcher for Android (API 24+).
 * See SPEC.md for the authoritative design.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <grp.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "aid.h"

/*
 * AOSP libselinux calls this bionic-private initializer from
 * selinux_android_setcon(). It is only exported by API 29+ libc, but runasx
 * targets API 24 and always runs in an already-initialized process, so a
 * no-op definition keeps the static link self-contained and API-compatible.
 */
void __system_properties_init(void) {}

/* libselinux (statically linked, see prebuilt/selinux/<abi>) */
extern int selinux_android_setcontext(uid_t uid, int isSystemServer,
                                      const char *seinfo, const char *name);
extern int getcon(char **con);
extern void freecon(char *con);

#define PACKAGES_LIST "/data/system/packages.list"
/* Keep in sync with AOSP android_filesystem_config.h; fallback if header is absent. */
#ifndef AID_APP_START
#define AID_APP_START 10000
#endif
#ifndef AID_USER_OFFSET
#define AID_USER_OFFSET 100000
#endif
#ifndef AID_APP_END
#define AID_APP_END 19999
#endif
#ifndef AID_EVERYBODY
#define AID_EVERYBODY 9997
#endif
#ifndef AID_CACHE_GID_START
#define AID_CACHE_GID_START 20000
#endif
#ifndef AID_SHARED_GID_START
#define AID_SHARED_GID_START 50000
#endif
#define MAX_GROUPS 128
#define MAX_CUSTOM_GROUPS 64
#define MAX_CUSTOM_ENV 64

struct identity {
    char pkg[256];
    char data_dir[512];
    char seinfo[128];
    char native_lib_dir[512];
    uid_t app_id;
    uid_t uid;
    gid_t gid;
    gid_t app_groups[MAX_GROUPS];
    size_t n_app_groups;
    gid_t groups[MAX_GROUPS];
    size_t ngroups;
    char context[512];
};

struct opts {
    const char *pkg;
    int user_id;
    int login;
    int verbose;
    int replace_groups;
    int preserve_env;
    const char *groups_spec;
    const char *home;
    const char *env_specs[MAX_CUSTOM_ENV];
    size_t n_env_specs;
    gid_t custom_gids[MAX_CUSTOM_GROUPS];
    size_t n_custom_gids;
    char **cmd;
};

static void usage(FILE *f)
{
    fprintf(f,
        "runasx - 以目标包的真实身份执行命令 (Android API 24+)\n"
        "\n"
        "用法:\n"
        "  runasx [选项] <包名> [-- <命令> [参数...]]\n"
        "\n"
        "选项:\n"
        "  -h, --help              显示本帮助并退出\n"
        "  -v, --verbose           成功时也打印最终身份到 stderr\n"
        "  -l, --login             使用登录态环境 (与 -、-i 等价)\n"
        "  -p, --preserve-environment\n"
        "                          保留调用者的环境变量，不自动整理 HOME/PATH\n"
        "      --home DIR         显式设置 HOME\n"
        "      --env NAME=VALUE   在子进程中设置环境变量 (可重复)\n"
        "      --user ID          Android 用户 ID，默认 0\n"
        "      --groups SPEC      追加补充组 (逗号分隔，数字 GID 或组名)\n"
        "      --replace-groups   用 --groups 覆盖固有组，而非追加\n"
        "      --                 停止选项解析，其后 token 作为命令与参数\n"
        "\n"
        "效果:\n"
        "  未指定命令：启动目标包对应的 shell；登录态设 HOME/PATH 并以 -l 启动。\n"
        "  指定命令：以目标 uid/gid/groups/SELinux context 直接 exec。\n"
        "\n"
        "示例:\n"
        "  runasx com.termux id\n"
        "  runasx -l com.termux\n"
        "  runasx --home /sdcard --env TMPDIR=/data/local/tmp com.termux sh\n");
}

static void print_identity(FILE *f, const char *label, uid_t uid, gid_t gid,
                           const gid_t *groups, size_t ngroups, const char *ctx)
{
    size_t i;
    fprintf(f, "%s: uid=%u gid=%u groups=", label, (unsigned)uid, (unsigned)gid);
    for (i = 0; i < ngroups; ++i) {
        if (i) fputc(',', f);
        fprintf(f, "%u", (unsigned)groups[i]);
    }
    if (!ngroups) fputc('-', f);
    fprintf(f, " context=%s\n", ctx ? ctx : "<未知>");
}

static void print_current(FILE *f)
{
    char *ctx = NULL;
    const char *c = "<未知>";
    int n = getgroups(0, NULL);
    gid_t *g = NULL;

    if (getcon(&ctx) == 0 && ctx) c = ctx;
    if (n > 0) {
        g = (gid_t *)malloc(sizeof(gid_t) * (size_t)n);
        if (g && getgroups(n, g) != n) {
            free(g);
            g = NULL;
            n = 0;
        }
    }
    print_identity(f, "current", getuid(), getgid(), g, g ? (size_t)n : 0, c);
    free(g);
    freecon(ctx);
}

static void print_target(FILE *f, const struct identity *id)
{
    print_identity(f, "target", id->uid, id->gid, id->groups, id->ngroups,
                   id->context[0] ? id->context : "<构造失败>");
}

/* Identity construction or drop-step failure: report per SPEC section 6 and exit. */
static void die_step(const char *step, int err, const struct identity *id,
                     int target_ready)
{
    fprintf(stderr, "runasx: %s 失败: %s\n", step, strerror(err));
    print_current(stderr);
    if (target_ready && id)
        print_target(stderr, id);
    else
        fprintf(stderr, "target: <构造失败>\n");
    exit(1);
}

static int is_decimal(const char *s)
{
    if (!s || !*s) return 0;
    for (; *s; ++s) if (*s < '0' || *s > '9') return 0;
    return 1;
}

static int is_gids_token(const char *s)
{
    int digit = 0;
    if (!s || !*s) return 0;
    for (; *s; ++s) {
        if (*s >= '0' && *s <= '9') digit = 1;
        else if (*s != ',') return 0;
    }
    return digit;
}

static int parse_gids_token(const char *tok, gid_t *out, size_t cap)
{
    size_t n = 0;
    const char *p = tok;
    while (*p && n < cap) {
        unsigned long v;
        char *end;
        if (*p == ',') { ++p; continue; }
        errno = 0;
        v = strtoul(p, &end, 10);
        if (errno || end == p) return -1;
        out[n++] = (gid_t)v;
        p = end;
        if (*p == ',') ++p;
        else if (*p) return -1;
    }
    return (int)n;
}

static int parse_user_id(const char *s, int *out)
{
    long v;
    char *end;
    errno = 0;
    v = strtol(s, &end, 10);
    if (errno || end == s || *end || v < 0 || v > 1000) return -1;
    *out = (int)v;
    return 0;
}

static int parse_groups_spec(const char *spec, struct opts *o)
{
    const char *p = spec;
    while (*p) {
        const char *start;
        char name[64];
        size_t len;
        gid_t gid;
        if (*p == ',') { ++p; continue; }
        start = p;
        while (*p && *p != ',') ++p;
        len = (size_t)(p - start);
        if (len == 0 || len >= sizeof(name)) return -1;
        memcpy(name, start, len);
        name[len] = '\0';
        if (is_decimal(name)) {
            unsigned long v;
            errno = 0;
            v = strtoul(name, NULL, 10);
            if (errno || v > (unsigned long)(gid_t)-1) {
                fprintf(stderr, "runasx: 非法 GID: %s\n", name);
                return -1;
            }
            gid = (gid_t)v;
        } else {
            int found = 0;
            gid = aid_lookup(name, &found);
            if (!found) {
                fprintf(stderr, "runasx: 未知组名: %s（请使用数字 GID）\n", name);
                return -1;
            }
        }
        if (o->n_custom_gids >= MAX_CUSTOM_GROUPS) return -1;
        o->custom_gids[o->n_custom_gids++] = gid;
    }
    return o->n_custom_gids > 0 ? 0 : -1;
}

/* Read /data/system/packages.list, tolerating field-count changes. */
static int read_identity(const char *pkg, int user_id, struct identity *id)
{
    FILE *fp = fopen(PACKAGES_LIST, "r");
    char line[8192];
    int found = 0;

    if (!fp) return -1;
    memset(id, 0, sizeof(*id));
    strncpy(id->pkg, pkg, sizeof(id->pkg) - 1);

    while (fgets(line, sizeof(line), fp)) {
        char *save = NULL;
        char *name, *uid_s, *dir, *seinfo, *tok;
        long app_id;
        int gids_seen = 0;

        name = strtok_r(line, " \t\r\n", &save);
        if (!name || strcmp(name, pkg) != 0) continue;
        uid_s = strtok_r(NULL, " \t\r\n", &save);   /* uid */
        (void)strtok_r(NULL, " \t\r\n", &save);     /* debug flag */
        dir = strtok_r(NULL, " \t\r\n", &save);     /* dataDir */
        seinfo = strtok_r(NULL, " \t\r\n", &save);  /* seinfo */
        if (!uid_s || !dir || !seinfo) continue;

        errno = 0;
        app_id = strtol(uid_s, NULL, 10);
        if (errno || app_id < 0) continue;

        strncpy(id->data_dir, dir, sizeof(id->data_dir) - 1);
        strncpy(id->seinfo, seinfo, sizeof(id->seinfo) - 1);
        id->app_id = (uid_t)app_id;

        while ((tok = strtok_r(NULL, " \t\r\n", &save)) != NULL) {
            if (!gids_seen) {
                /* Only the field right after seinfo is gids; later numeric
                 * tokens are profile/version flags, not supplementary groups. */
                gids_seen = 1;
                if (strcmp(tok, "none") == 0) continue;
                if (is_gids_token(tok)) {
                    int n = parse_gids_token(tok, id->app_groups,
                                             MAX_GROUPS - id->n_app_groups);
                    if (n > 0) id->n_app_groups += (size_t)n;
                }
            } else if (tok[0] == '/' && strstr(tok, "/lib/")) {
                strncpy(id->native_lib_dir, tok, sizeof(id->native_lib_dir) - 1);
            }
        }
        found = 1;
        break;
    }
    fclose(fp);
    if (!found) return -1;

    /* Shared system uid is not offset; regular apps use userId*100000 + appId. */
    if (id->app_id < AID_APP_START)
        id->uid = id->app_id;
    else
        id->uid = (uid_t)((long long)user_id * AID_USER_OFFSET +
                          (id->app_id % AID_USER_OFFSET));
    id->gid = id->uid;

    /* Groups zygote/AMS derives from uid in addition to packages.list gids. */
    if (id->n_app_groups < MAX_GROUPS)
        id->app_groups[id->n_app_groups++] =
            (gid_t)((long long)user_id * AID_USER_OFFSET + AID_EVERYBODY);
    {
        /* AMS uses appId (uid % 100000), not the full uid from packages.list. */
        uid_t app_id = id->app_id % AID_USER_OFFSET;
        if (app_id >= AID_APP_START && app_id <= AID_APP_END) {
            if (id->n_app_groups < MAX_GROUPS)
                id->app_groups[id->n_app_groups++] = (gid_t)(AID_CACHE_GID_START + app_id);
            if (id->n_app_groups < MAX_GROUPS)
                id->app_groups[id->n_app_groups++] = (gid_t)(AID_SHARED_GID_START + app_id);
        }
    }
    return 0;
}

/* Append a gid in first-occurrence order, dropping duplicates and overflow. */
static void append_gid(struct identity *id, gid_t gid)
{
    size_t j;
    if (id->ngroups >= MAX_GROUPS) return;
    for (j = 0; j < id->ngroups; ++j)
        if (id->groups[j] == gid) return;
    id->groups[id->ngroups++] = gid;
}

static void build_groups(struct identity *id, const struct opts *o)
{
    size_t i;
    id->ngroups = 0;
    if (!o->replace_groups) {
        for (i = 0; i < id->n_app_groups; ++i)
            append_gid(id, id->app_groups[i]);
    }
    for (i = 0; i < o->n_custom_gids; ++i)
        append_gid(id, o->custom_gids[i]);
}

static void drop_cap_bset(void)
{
    int cap;
    for (cap = 0; cap <= 63; ++cap)
        (void)prctl(PR_CAPBSET_DROP, cap, 0, 0, 0);
}

static const char *find_executable(const char *cmd, const struct identity *id,
                                   char *out, size_t outsz)
{
    char candidate[PATH_MAX];

    if (strchr(cmd, '/')) {
        if (access(cmd, X_OK) == 0) return cmd;
        snprintf(candidate, sizeof(candidate), "%s/%s", id->data_dir, cmd);
        if (access(candidate, X_OK) == 0) {
            strncpy(out, candidate, outsz - 1);
            return out;
        }
        errno = ENOENT;
        return NULL;
    } else {
        const char *path = getenv("PATH");
        char copy[PATH_MAX];
        char *save = NULL;
        char *dir;
        if (!path || !*path) path = "/system/bin:/system/xbin";
        strncpy(copy, path, sizeof(copy) - 1);
        for (dir = strtok_r(copy, ":", &save); dir;
             dir = strtok_r(NULL, ":", &save)) {
            snprintf(candidate, sizeof(candidate), "%s/%s", dir, cmd);
            if (access(candidate, X_OK) == 0) {
                strncpy(out, candidate, outsz - 1);
                return out;
            }
        }
        snprintf(candidate, sizeof(candidate), "%s/%s", id->data_dir, cmd);
        if (access(candidate, X_OK) == 0) {
            strncpy(out, candidate, outsz - 1);
            return out;
        }
        errno = ENOENT;
        return NULL;
    }
}

/* Always write the chosen path into out so it survives later setenv() calls. */
static const char *choose_shell(const struct identity *id, const char *home,
                                char *out, size_t outsz)
{
    static const char *suffixes[] = {
        "files/usr/bin/bash", "files/usr/bin/zsh", "bin/sh"
    };
    const char *envsh = getenv("SHELL");
    size_t i;

    (void)id;
    if (envsh && envsh[0] == '/' && access(envsh, X_OK) == 0) {
        snprintf(out, outsz, "%s", envsh);
        return out;
    }
    for (i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
        snprintf(out, outsz, "%s/%s", home, suffixes[i]);
        if (access(out, X_OK) == 0) return out;
    }
    snprintf(out, outsz, "%s", "/system/bin/sh");
    return out;
}

static void setup_env(const struct identity *id, const struct opts *o,
                      char *home, size_t homesz)
{
    char path[PATH_MAX];

    /* home is also used as the shell lookup root, so always resolve it. */
    if (o->home) {
        snprintf(home, homesz, "%s", o->home);
    } else if (o->login) {
        if (o->user_id == 0)
            snprintf(home, homesz, "/data/data/%s", id->pkg);
        else
            snprintf(home, homesz, "/data/user/%d/%s", o->user_id, id->pkg);
        if (o->user_id != 0) {
            struct stat st;
            if (stat(home, &st) != 0)
                snprintf(home, homesz, "/data/data/%s", id->pkg);
        }
    } else {
        snprintf(home, homesz, "%s", id->data_dir);
    }

    if (o->preserve_env) return;

    /* Native libraries must stay discoverable in both login and non-login modes. */
    if (id->native_lib_dir[0])
        setenv("LD_LIBRARY_PATH", id->native_lib_dir, 1);
    if (!o->login && !o->home) return;

    if (o->login) unsetenv("LD_PRELOAD");
    setenv("HOME", home, 1);
    if (o->login) {
        snprintf(path, sizeof(path), "/system/bin:/system/xbin:%s/files/usr/bin:%s/bin",
                 home, home);
        setenv("PATH", path, 1);
        if (chdir(home) != 0) {
            /* Keep the current directory when HOME is absent; not fatal. */
        }
    }
}

/* Apply explicit --env NAME=VALUE overrides after implicit setup. */
static void apply_env(const struct opts *o)
{
    char name[256];
    size_t i;

    for (i = 0; i < o->n_env_specs; ++i) {
        const char *spec = o->env_specs[i];
        const char *eq = strchr(spec, '=');
        size_t len;
        if (!eq) continue;
        len = (size_t)(eq - spec);
        if (len == 0 || len >= sizeof(name)) continue;
        memcpy(name, spec, len);
        name[len] = '\0';
        setenv(name, eq + 1, 1);
    }
}

int main(int argc, char **argv)
{
    struct opts o;
    struct identity id;
    int i = 1, parsing = 1;
    char home[PATH_MAX];
    char exec_path[PATH_MAX];
    char shell_buf[PATH_MAX];
    const char *exe;

    memset(&o, 0, sizeof(o));
    o.user_id = 0;

    while (i < argc) {
        const char *a = argv[i];
        if (parsing && strcmp(a, "--") == 0) { parsing = 0; ++i; continue; }
        if (parsing && strcmp(a, "--user") == 0) {
            if (++i >= argc || parse_user_id(argv[i], &o.user_id) != 0) {
                usage(stderr);
                return 2;
            }
            ++i;
            continue;
        }
        if (parsing && strcmp(a, "--groups") == 0) {
            if (++i >= argc) { usage(stderr); return 2; }
            o.groups_spec = argv[i++];
            continue;
        }
        if (parsing && (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0)) {
            usage(stdout);
            return 0;
        }
        if (parsing && strcmp(a, "--replace-groups") == 0) { o.replace_groups = 1; ++i; continue; }
        if (parsing && (strcmp(a, "-v") == 0 || strcmp(a, "--verbose") == 0)) {
            o.verbose = 1; ++i; continue;
        }
        if (parsing && (strcmp(a, "-p") == 0 || strcmp(a, "--preserve-environment") == 0)) {
            o.preserve_env = 1; ++i; continue;
        }
        if (parsing && strcmp(a, "--home") == 0) {
            if (++i >= argc) { usage(stderr); return 2; }
            o.home = argv[i++];
            continue;
        }
        if (parsing && strcmp(a, "--env") == 0) {
            if (++i >= argc || argv[i][0] == '=' || !strchr(argv[i], '=') ||
                o.n_env_specs >= MAX_CUSTOM_ENV) { usage(stderr); return 2; }
            o.env_specs[o.n_env_specs++] = argv[i++];
            continue;
        }
        if (parsing && (strcmp(a, "-") == 0 || strcmp(a, "-i") == 0 ||
                        strcmp(a, "-l") == 0 || strcmp(a, "--login") == 0)) {
            o.login = 1; ++i; continue;
        }
        if (!o.pkg) { o.pkg = a; ++i; continue; }
        o.cmd = &argv[i];
        break;
    }

    if (!o.pkg) { usage(stderr); return 2; }

    if (read_identity(o.pkg, o.user_id, &id) != 0) {
        fprintf(stderr,
                "runasx: 无法构造目标身份: 包 '%s' 未在 %s 中找到或文件不可读\n",
                o.pkg, PACKAGES_LIST);
        print_current(stderr);
        fprintf(stderr, "target: <构造失败>\n");
        return 1;
    }

    /* Group resolution is identity construction, not a CLI usage error (SPEC 6). */
    if (o.groups_spec && parse_groups_spec(o.groups_spec, &o) != 0) {
        fprintf(stderr, "runasx: --groups 解析失败\n");
        print_current(stderr);
        print_identity(stderr, "target", id.uid, id.gid, NULL, 0,
                       "<构造失败: 组解析失败>");
        return 1;
    }
    build_groups(&id, &o);

    /* Follow zygote: drop groups and uid/gid before the SELinux transition.
     * setcon() into the app domain would revoke CAP_SETGID/CAP_SETUID first. */
    if (setgroups(id.ngroups, id.groups) != 0)
        die_step("setgroups", errno, &id, 1);
    drop_cap_bset();
    if (setresgid(id.gid, id.gid, id.gid) != 0)
        die_step("setresgid", errno, &id, 1);
    if (setresuid(id.uid, id.uid, id.uid) != 0)
        die_step("setresuid", errno, &id, 1);

    /* Set the target context last, as zygote does. */
    if (selinux_android_setcontext(id.uid, 0, id.seinfo, id.pkg) != 0)
        die_step("SELinux 上下文构造", errno, &id, 1);
    {
        char *ctx = NULL;
        if (getcon(&ctx) == 0 && ctx) {
            strncpy(id.context, ctx, sizeof(id.context) - 1);
            freecon(ctx);
        } else {
            strncpy(id.context, "<未知>", sizeof(id.context) - 1);
        }
    }

    if (o.verbose) print_target(stderr, &id);

    setup_env(&id, &o, home, sizeof(home));
    apply_env(&o);

    if (o.login || !o.cmd) {
        /* Pick the target shell first, then publish it via SHELL to the child. */
        const char *shell = choose_shell(&id, home, shell_buf, sizeof(shell_buf));
        setenv("SHELL", shell, 1);
        if (!o.cmd) {
            const char *base = strrchr(shell, '/');
            char arg0[256];
            char *sargv[3];
            base = base ? base + 1 : shell;
            snprintf(arg0, sizeof(arg0), "%s%s", o.login ? "-" : "", base);
            sargv[0] = arg0;
            sargv[1] = o.login ? (char *)"-l" : NULL;
            sargv[2] = NULL;
            execve(shell, sargv, environ);
            fprintf(stderr, "runasx: 启动 shell 失败: %s\n", strerror(errno));
            print_current(stderr);
            print_target(stderr, &id);
            return 127;
        }
    }

    exe = find_executable(o.cmd[0], &id, exec_path, sizeof(exec_path));
    if (!exe) {
        fprintf(stderr, "runasx: 命令未找到: %s\n", o.cmd[0]);
        print_current(stderr);
        print_target(stderr, &id);
        return 127;
    }
    execve(exe, o.cmd, environ);
    fprintf(stderr, "runasx: execve 失败: %s\n", strerror(errno));
    print_current(stderr);
    print_target(stderr, &id);
    return 127;
}
