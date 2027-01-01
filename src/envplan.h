#ifndef RUNASX_ENVPLAN_H
#define RUNASX_ENVPLAN_H

#include <stddef.h>
#include <sys/types.h>

#include "cli.h"
#include "identity.h"

typedef struct {
    char **items; /* NULL-terminated */
    size_t count;
    size_t cap;
} env_vec_t;

void env_vec_init(env_vec_t *v);
void env_vec_free(env_vec_t *v);
int env_vec_copy_from(env_vec_t *dst, char *const *src);
const char *env_vec_get(const env_vec_t *v, const char *name);
void env_vec_set(env_vec_t *v, const char *name, const char *value);
void env_vec_unset(env_vec_t *v, const char *name);

/* True when path is absolute, a regular file, and executable by target identity. */
int runasx_is_usable_exec(const char *path, uid_t final_uid, gid_t final_gid, const gid_list_t *gids);

/* finalHome per SPEC.md §5.3. Caller owns result. */
char *runasx_derive_final_home(const identity_t *id, const char *explicit_home);

/* Shell selection per SPEC.md §5.3. Caller owns result; NULL when none usable. */
char *runasx_select_shell(const char *root, const char *orig_shell, uid_t uid, gid_t gid, const gid_list_t *gids);

typedef struct {
    env_vec_t env;
    char *final_home; /* login mode only: explicit --home or derived home */
    char *shell_path; /* selected shell, may be NULL when no shell is needed */
} exec_env_t;

void exec_env_init(exec_env_t *plan);
void exec_env_free(exec_env_t *plan);

/* Builds the final child environment per SPEC.md §5.3.
 * Returns 0 on success, -1 with *err set when no usable shell exists. */
int build_exec_env(const identity_t *id, const cli_opts_t *cli, char *const *caller_env,
                   exec_env_t *out, char **err);

#endif /* RUNASX_ENVPLAN_H */
