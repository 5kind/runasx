#include "exec.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "util.h"

static int exec_command(const cli_opts_t *cli, const identity_t *id, const exec_env_t *plan) {
    char *const *cmd = cli->cmd_argv;
    char *const *envp = plan->env.items;

    if (strchr(cmd[0], '/') != NULL) {
        execve(cmd[0], cmd, envp);
        return -1;
    }

    int last_errno = ENOENT;
    const char *path = env_vec_get(&plan->env, "PATH");
    if (path && path[0] != '\0') {
        char *copy = xstrdup(path);
        char *save = NULL;
        for (char *dir = strtok_r(copy, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
            if (dir[0] == '\0') {
                continue;
            }
            char *cand = xasprintf("%s/%s", dir, cmd[0]);
            execve(cand, cmd, envp);
            int e = errno;
            free(cand);
            if (e == ENOENT || e == EACCES) {
                last_errno = e;
                continue;
            }
            free(copy);
            errno = e;
            return -1;
        }
        free(copy);
    }

    char *fallback = xasprintf("%s/%s", id->data_dir, cmd[0]);
    if (runasx_is_usable_exec(fallback, id->final_uid, id->final_gid, &id->gids)) {
        execve(fallback, cmd, envp);
        int e = errno;
        free(fallback);
        errno = e;
        return -1;
    }
    int exists = access(fallback, F_OK) == 0;
    free(fallback);
    errno = exists ? EACCES : last_errno;
    return -1;
}

static int exec_shell(const cli_opts_t *cli, const exec_env_t *plan) {
    const char *shell = plan->shell_path;
    if (!shell || shell[0] == '\0') {
        errno = ENOENT;
        return -1;
    }
    const char *base = strrchr(shell, '/');
    base = base ? base + 1 : shell;

    if (cli->login) {
        char *argv0 = xasprintf("-%s", base);
        char *argv[] = {argv0, "-l", NULL};
        execve(shell, argv, plan->env.items);
        int e = errno;
        free(argv0);
        errno = e;
        return -1;
    }
    char *argv[] = {(char *)base, NULL};
    execve(shell, argv, plan->env.items);
    return -1;
}

int runasx_exec_child(const cli_opts_t *cli, const identity_t *id, const exec_env_t *plan) {
    if (cli->cmd_argc > 0) {
        return exec_command(cli, id, plan);
    }
    return exec_shell(cli, plan);
}
