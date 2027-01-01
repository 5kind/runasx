#ifndef RUNASX_GROUPS_H
#define RUNASX_GROUPS_H

#include <stddef.h>
#include <sys/types.h>

typedef struct {
    gid_t *items;
    size_t count;
    size_t cap;
} gid_list_t;

enum {
    GROUPS_OK = 0,
    GROUPS_ERR_SYNTAX = 1,
    GROUPS_ERR_UNKNOWN = 2,
};

void gid_list_init(gid_list_t *list);
void gid_list_free(gid_list_t *list);
int gid_list_push(gid_list_t *list, gid_t gid);
int gid_list_push_unique(gid_list_t *list, gid_t gid);
int gid_list_contains(const gid_list_t *list, gid_t gid);

/* Validate --groups token syntax and numeric range (SPEC.md §3.3). */
int groups_spec_validate(const char *spec, char **err);

/* Validate and resolve all tokens; names go through src/aid.h (no getgrnam). */
int groups_spec_resolve(const char *spec, gid_list_t *out, char **err);

#endif /* RUNASX_GROUPS_H */
