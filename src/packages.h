#ifndef RUNASX_PACKAGES_H
#define RUNASX_PACKAGES_H

#include <stddef.h>
#include <sys/types.h>

/* Parsed subset of one /data/system/packages.list entry (SPEC.md §3.1). */
typedef struct {
    char *name;
    uid_t uid_field;
    char *data_dir;
    char *seinfo;
    gid_t *gids;
    size_t ngids;
    char *native_lib_dir; /* NULL when no /...lib/ token is present */
} package_info_t;

void package_info_init(package_info_t *p);
void package_info_free(package_info_t *p);

/* Parse one line. Returns 0 on success, -1 on malformed input with *err set. */
int package_parse_line(const char *line, package_info_t *out, char **err);

/* Load the first entry whose package name equals pkg. Returns 0 on success. */
int package_load(const char *path, const char *pkg, package_info_t *out, char **err);

#endif /* RUNASX_PACKAGES_H */
