#include "cli.h"

#include <stdlib.h>
#include <string.h>

#include "groups.h"
#include "util.h"

void cli_opts_init(cli_opts_t *opts) {
    memset(opts, 0, sizeof(*opts));
}

void cli_opts_free(cli_opts_t *opts) {
    if (!opts) {
        return;
    }
    free(opts->pkg);
    free(opts->groups_spec);
    free(opts->home);
    for (size_t i = 0; i < opts->nenvs; i++) {
        free(opts->envs[i].name);
        free(opts->envs[i].value);
    }
    free(opts->envs);
    cli_opts_init(opts);
}

void cli_print_usage(FILE *out) {
    fprintf(out,
            "Usage: runasx <package-name> [options] [--] [command [args...]]\n"
            "\n"
            "Switch the calling process (typically root) to the target package's\n"
            "runtime identity (uid, gid, supplementary groups, SELinux context)\n"
            "and exec the given command or an interactive shell.\n"
            "\n"
            "Options:\n"
            "  --user <userId>              Android user id (default 0)\n"
            "  -, -i, -l, --login           login shell mode\n"
            "  --groups <spec>              comma-separated GIDs or group names to add\n"
            "  --replace-groups             replace inherent groups instead of appending\n"
            "  -p, --preserve-environment   keep caller environment (only --home/--env apply)\n"
            "  --home <dir>                 set HOME explicitly\n"
            "  --env NAME=VALUE             set/replace an environment variable (repeatable)\n"
            "  -v, --verbose                print final identity on success\n"
            "  -h, --help                   show this help and exit 0\n"
            "  --                           end option parsing\n"
            "\n"
            "Exit status: 0 success, 1 identity/switch failure, 2 usage error,\n"
            "127 command/shell exec failure.\n");
}

static int need_value(int argc, char **argv, int *i, const char *opt, const char **out, char **err) {
    if (*i + 1 >= argc) {
        set_error(err, "option %s requires a value", opt);
        return -1;
    }
    *i += 1;
    *out = argv[*i];
    return 0;
}

static int parse_env_pair(const char *arg, cli_opts_t *opts, char **err) {
    const char *eq = strchr(arg, '=');
    if (!eq || eq == arg) {
        set_error(err, "--env requires NAME=VALUE with non-empty NAME");
        return -1;
    }
    size_t nlen = (size_t)(eq - arg);
    char *name = xmalloc(nlen + 1);
    memcpy(name, arg, nlen);
    name[nlen] = '\0';
    char *value = xstrdup(eq + 1);
    opts->envs = xrealloc(opts->envs, (opts->nenvs + 1) * sizeof(*opts->envs));
    opts->envs[opts->nenvs].name = name;
    opts->envs[opts->nenvs].value = value;
    opts->nenvs++;
    return 0;
}

int cli_parse(int argc, char **argv, cli_opts_t *opts, char **err) {
    cli_opts_init(opts);
    int i = 1;
    int pkg_set = 0;
    int cmd_index = 0;

    while (i < argc) {
        char *tok = argv[i];
        if (strcmp(tok, "--") == 0) {
            i++;
            if (!pkg_set) {
                if (i >= argc) {
                    set_error(err, "missing package name");
                    cli_opts_free(opts);
                    return CLI_ERR;
                }
                opts->pkg = xstrdup(argv[i++]);
                pkg_set = 1;
            }
            if (i < argc) {
                cmd_index = i;
            }
            break;
        }
        if (tok[0] != '-') {
            if (!pkg_set) {
                opts->pkg = xstrdup(tok);
                pkg_set = 1;
                i++;
                continue;
            }
            cmd_index = i;
            break;
        }
        if (tok[0] == '-' && tok[1] == '\0') {
            opts->login = 1;
            i++;
            continue;
        }
        if (strcmp(tok, "-i") == 0 || strcmp(tok, "-l") == 0 || strcmp(tok, "--login") == 0) {
            opts->login = 1;
            i++;
            continue;
        }
        if (strcmp(tok, "-h") == 0 || strcmp(tok, "--help") == 0) {
            cli_opts_free(opts);
            opts->help = 1;
            return CLI_HELP;
        }
        if (strcmp(tok, "-p") == 0 || strcmp(tok, "--preserve-environment") == 0) {
            opts->preserve_env = 1;
            i++;
            continue;
        }
        if (strcmp(tok, "--replace-groups") == 0) {
            opts->replace_groups = 1;
            i++;
            continue;
        }
        if (strcmp(tok, "-v") == 0 || strcmp(tok, "--verbose") == 0) {
            opts->verbose = 1;
            i++;
            continue;
        }
        if (strcmp(tok, "--user") == 0) {
            const char *val = NULL;
            if (need_value(argc, argv, &i, tok, &val, err) != 0) {
                cli_opts_free(opts);
                return CLI_ERR;
            }
            uint64_t v = 0;
            if (parse_decimal_u64(val, &v) != 0) {
                set_error(err, "invalid --user value: %s", val);
                cli_opts_free(opts);
                return CLI_ERR;
            }
            opts->user_id = v;
            i++;
            continue;
        }
        if (strcmp(tok, "--groups") == 0) {
            const char *val = NULL;
            if (need_value(argc, argv, &i, tok, &val, err) != 0) {
                cli_opts_free(opts);
                return CLI_ERR;
            }
            if (groups_spec_validate(val, err) != GROUPS_OK) {
                cli_opts_free(opts);
                return CLI_ERR;
            }
            free(opts->groups_spec);
            opts->groups_spec = xstrdup(val);
            i++;
            continue;
        }
        if (strcmp(tok, "--home") == 0) {
            const char *val = NULL;
            if (need_value(argc, argv, &i, tok, &val, err) != 0) {
                cli_opts_free(opts);
                return CLI_ERR;
            }
            if (val[0] == '\0') {
                set_error(err, "--home requires a non-empty value");
                cli_opts_free(opts);
                return CLI_ERR;
            }
            free(opts->home);
            opts->home = xstrdup(val);
            i++;
            continue;
        }
        if (strcmp(tok, "--env") == 0) {
            const char *val = NULL;
            if (need_value(argc, argv, &i, tok, &val, err) != 0) {
                cli_opts_free(opts);
                return CLI_ERR;
            }
            if (parse_env_pair(val, opts, err) != 0) {
                cli_opts_free(opts);
                return CLI_ERR;
            }
            i++;
            continue;
        }
        set_error(err, "unknown option: %s", tok);
        cli_opts_free(opts);
        return CLI_ERR;
    }

    if (!pkg_set) {
        set_error(err, "missing package name");
        cli_opts_free(opts);
        return CLI_ERR;
    }
    if (cmd_index > 0) {
        opts->cmd_argv = &argv[cmd_index];
        opts->cmd_argc = argc - cmd_index;
    }
    return CLI_OK;
}
