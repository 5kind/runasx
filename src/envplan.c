#include "envplan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "util.h"

void env_vec_init(env_vec_t *v) {
    v->items = NULL;
    v->count = 0;
    v->cap = 0;
}

void env_vec_free(env_vec_t *v) {
    if (!v) {
        return;
    }
    for (size_t i = 0; i < v->count; i++) {
        free(v->items[i]);
    }
    free(v->items);
    env_vec_init(v);
}

static void env_vec_reserve(env_vec_t *v, size_t need_count) {
    size_t need = need_count + 1; /* NULL terminator */
    if (need <= v->cap) {
        return;
    }
    size_t cap = v->cap ? v->cap : 16;
    while (cap < need) {
        cap *= 2;
    }
    v->items = xrealloc(v->items, cap * sizeof(*v->items));
    v->cap = cap;
}

static void env_vec_push(env_vec_t *v, char *owned) {
    env_vec_reserve(v, v->count + 1);
    v->items[v->count++] = owned;
    v->items[v->count] = NULL;
}

int env_vec_copy_from(env_vec_t *dst, char *const *src) {
    env_vec_init(dst);
    if (!src) {
        return 0;
    }
    for (size_t i = 0; src[i]; i++) {
        env_vec_push(dst, xstrdup(src[i]));
    }
    return 0;
}

static int name_matches(const char *entry, const char *name, size_t nlen) {
    return strncmp(entry, name, nlen) == 0 && entry[nlen] == '=';
}

const char *env_vec_get(const env_vec_t *v, const char *name) {
    size_t nlen = strlen(name);
    for (size_t i = 0; i < v->count; i++) {
        if (name_matches(v->items[i], name, nlen)) {
            return v->items[i] + nlen + 1;
        }
    }
    return NULL;
}

void env_vec_set(env_vec_t *v, const char *name, const char *value) {
    size_t nlen = strlen(name);
    char *entry = xasprintf("%s=%s", name, value);
    for (size_t i = 0; i < v->count; i++) {
        if (name_matches(v->items[i], name, nlen)) {
            free(v->items[i]);
            v->items[i] = entry;
            return;
        }
    }
    env_vec_push(v, entry);
}

void env_vec_unset(env_vec_t *v, const char *name) {
    size_t nlen = strlen(name);
    size_t w = 0;
    for (size_t i = 0; i < v->count; i++) {
        if (name_matches(v->items[i], name, nlen)) {
            free(v->items[i]);
            continue;
        }
        v->items[w++] = v->items[i];
    }
    v->count = w;
    if (v->items) {
        v->items[w] = NULL;
    }
}

int runasx_is_usable_exec(const char *path, uid_t final_uid, gid_t final_gid, const gid_list_t *gids) {
    if (!path || path[0] != '/') {
        return 0;
    }
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return 0;
    }
    mode_t mode = st.st_mode;
    if (final_uid == 0) {
        return (mode & 0111) != 0;
    }
    if (st.st_uid == final_uid) {
        return (mode & 0100) != 0;
    }
    if (st.st_gid == final_gid || (gids && gid_list_contains(gids, st.st_gid))) {
        return (mode & 0010) != 0;
    }
    return (mode & 0001) != 0;
}

char *runasx_derive_final_home(const identity_t *id, const char *explicit_home) {
    if (explicit_home) {
        return xstrdup(explicit_home);
    }
    if (id->effective_user_id == 0) {
        return xasprintf("/data/data/%s", id->pkg_name);
    }
    char *user_home = xasprintf("/data/user/%u/%s", id->effective_user_id, id->pkg_name);
    struct stat st;
    if (stat(user_home, &st) == 0) {
        return user_home;
    }
    free(user_home);
    return xasprintf("/data/data/%s", id->pkg_name);
}

char *runasx_select_shell(const char *root, const char *orig_shell, uid_t uid, gid_t gid, const gid_list_t *gids) {
    if (orig_shell && orig_shell[0] == '/' && runasx_is_usable_exec(orig_shell, uid, gid, gids)) {
        return xstrdup(orig_shell);
    }
    static const char *const suffixes[] = {
        "/files/usr/bin/bash",
        "/files/usr/bin/zsh",
        "/bin/sh",
    };
    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
        char *cand = xasprintf("%s%s", root, suffixes[i]);
        if (runasx_is_usable_exec(cand, uid, gid, gids)) {
            return cand;
        }
        free(cand);
    }
    const char *fallback = "/system/bin/sh";
    if (runasx_is_usable_exec(fallback, uid, gid, gids)) {
        return xstrdup(fallback);
    }
    return NULL;
}

void exec_env_init(exec_env_t *plan) {
    env_vec_init(&plan->env);
    plan->final_home = NULL;
    plan->shell_path = NULL;
}

void exec_env_free(exec_env_t *plan) {
    if (!plan) {
        return;
    }
    env_vec_free(&plan->env);
    free(plan->final_home);
    free(plan->shell_path);
    exec_env_init(plan);
}

int build_exec_env(const identity_t *id, const cli_opts_t *cli, char *const *caller_env,
                   exec_env_t *out, char **err) {
    exec_env_init(out);
    if (!caller_env) {
        static char *const empty_env[] = {NULL};
        caller_env = empty_env;
    }
    env_vec_copy_from(&out->env, caller_env);

    if (cli->login) {
        out->final_home = runasx_derive_final_home(id, cli->home);
    }

    int need_shell = (cli->cmd_argc == 0) || (cli->login && !cli->preserve_env);
    if (need_shell) {
        const char *root = cli->login ? out->final_home : id->data_dir;
        const char *orig_shell = env_vec_get(&out->env, "SHELL");
        out->shell_path = runasx_select_shell(root, orig_shell, id->final_uid, id->final_gid, &id->gids);
        if (!out->shell_path) {
            set_error(err, "no usable shell found");
            exec_env_free(out);
            return -1;
        }
    }

    int native_lib_present = id->native_lib_dir && id->native_lib_dir[0] != '\0';
    if (!cli->preserve_env) {
        if (cli->login) {
            env_vec_unset(&out->env, "LD_PRELOAD");
            env_vec_set(&out->env, "HOME", out->final_home);
            env_vec_set(&out->env, "SHELL", out->shell_path);
            char *path = xasprintf("%s/files/usr/bin:%s/bin:/system/bin:/system/xbin",
                                   out->final_home, out->final_home);
            env_vec_set(&out->env, "PATH", path);
            free(path);
            if (native_lib_present) {
                env_vec_set(&out->env, "LD_LIBRARY_PATH", id->native_lib_dir);
            }
        } else {
            if (native_lib_present) {
                env_vec_set(&out->env, "LD_LIBRARY_PATH", id->native_lib_dir);
            }
            if (cli->cmd_argc == 0) {
                env_vec_set(&out->env, "SHELL", out->shell_path);
            }
        }
    }
    if (cli->home) {
        env_vec_set(&out->env, "HOME", cli->home);
    }
    for (size_t i = 0; i < cli->nenvs; i++) {
        env_vec_set(&out->env, cli->envs[i].name, cli->envs[i].value);
    }
    return 0;
}
