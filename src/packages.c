#include "packages.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

void package_info_init(package_info_t *p) {
    memset(p, 0, sizeof(*p));
}

void package_info_free(package_info_t *p) {
    if (!p) {
        return;
    }
    free(p->name);
    free(p->data_dir);
    free(p->seinfo);
    free(p->gids);
    free(p->native_lib_dir);
    memset(p, 0, sizeof(*p));
}

static int parse_gids_token(const char *token, package_info_t *out, char **err) {
    if (strcmp(token, "none") == 0) {
        return 0;
    }
    size_t cap = 0;
    const char *p = token;
    while (1) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        if (len == 0) {
            set_error(err, "malformed gids field '%s'", token);
            return -1;
        }
        char *part = xmalloc(len + 1);
        memcpy(part, p, len);
        part[len] = '\0';
        uint32_t gid = 0;
        if (parse_decimal_u32(part, &gid) != 0) {
            set_error(err, "malformed gid '%s'", part);
            free(part);
            return -1;
        }
        free(part);
        if (out->ngids == cap) {
            cap = cap ? cap * 2 : 8;
            out->gids = xrealloc(out->gids, cap * sizeof(*out->gids));
        }
        out->gids[out->ngids++] = (gid_t)gid;
        if (!comma) {
            break;
        }
        p = comma + 1;
    }
    return 0;
}

int package_parse_line(const char *line, package_info_t *out, char **err) {
    package_info_t tmp;
    package_info_init(&tmp);

    char *copy = xstrdup(line);
    char *save = NULL;
    char *tokens[128];
    size_t ntokens = 0;
    for (char *tok = strtok_r(copy, " \t\r\n", &save); tok && ntokens < 128;
         tok = strtok_r(NULL, " \t\r\n", &save)) {
        tokens[ntokens++] = tok;
    }
    if (ntokens < 5) {
        set_error(err, "malformed packages.list line (fewer than 5 fields)");
        free(copy);
        return -1;
    }

    tmp.name = xstrdup(tokens[0]);
    uint32_t uid = 0;
    if (parse_decimal_u32(tokens[1], &uid) != 0) {
        set_error(err, "malformed uid field '%s' for %s", tokens[1], tokens[0]);
        free(copy);
        package_info_free(&tmp);
        return -1;
    }
    tmp.uid_field = (uid_t)uid;
    tmp.data_dir = xstrdup(tokens[3]);
    tmp.seinfo = xstrdup(tokens[4]);

    if (ntokens >= 6) {
        if (parse_gids_token(tokens[5], &tmp, err) != 0) {
            free(copy);
            package_info_free(&tmp);
            return -1;
        }
    }

    for (size_t i = 6; i < ntokens; i++) {
        if (!tmp.native_lib_dir && tokens[i][0] == '/' && strstr(tokens[i], "/lib/")) {
            tmp.native_lib_dir = xstrdup(tokens[i]);
        }
    }

    free(copy);
    *out = tmp;
    return 0;
}

static int line_starts_with_package(const char *line, const char *pkg) {
    while (*line == ' ' || *line == '\t') {
        line++;
    }
    size_t len = strlen(pkg);
    if (strncmp(line, pkg, len) != 0) {
        return 0;
    }
    char c = line[len];
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\0';
}

int package_load(const char *path, const char *pkg, package_info_t *out, char **err) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        set_error(err, "cannot open %s: %s", path, strerror(errno));
        return -1;
    }
    char *line = NULL;
    size_t cap = 0;
    ssize_t n = 0;
    int rc = -1;
    while ((n = getline(&line, &cap, fp)) != -1) {
        if (!line_starts_with_package(line, pkg)) {
            continue;
        }
        if (package_parse_line(line, out, err) != 0) {
            rc = -1;
            free(line);
            fclose(fp);
            return rc;
        }
        rc = 0;
        break;
    }
    free(line);
    fclose(fp);
    if (rc != 0) {
        set_error(err, "package not found: %s", pkg);
    }
    return rc;
}
