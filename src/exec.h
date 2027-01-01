#ifndef RUNASX_EXEC_H
#define RUNASX_EXEC_H

#include "cli.h"
#include "envplan.h"
#include "identity.h"

/* Executes the command or shell per SPEC.md §5.3.
 * Returns only on failure, with errno set. */
int runasx_exec_child(const cli_opts_t *cli, const identity_t *id, const exec_env_t *plan);

#endif /* RUNASX_EXEC_H */
