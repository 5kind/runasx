#ifndef RUNASX_CLI_H
#define RUNASX_CLI_H

#include <stdint.h>
#include <stdio.h>

typedef struct {
    char *name;
    char *value;
} cli_env_pair_t;

typedef struct {
    char *pkg;
    uint64_t user_id;
    int login;
    char *groups_spec;
    int replace_groups;
    int preserve_env;
    char *home;
    cli_env_pair_t *envs;
    size_t nenvs;
    int verbose;
    char **cmd_argv;
    int cmd_argc;
    int help;
} cli_opts_t;

enum {
    CLI_OK = 0,
    CLI_HELP = 1,
    CLI_ERR = 2,
};

void cli_opts_init(cli_opts_t *opts);
void cli_opts_free(cli_opts_t *opts);

/* Parses argv according to SPEC.md §5.1. On CLI_ERR, *err is set. */
int cli_parse(int argc, char **argv, cli_opts_t *opts, char **err);
void cli_print_usage(FILE *out);

#endif /* RUNASX_CLI_H */
