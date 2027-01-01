#ifndef RUNASX_IDENTITY_H
#define RUNASX_IDENTITY_H

#include <stdint.h>
#include <sys/types.h>

#include "groups.h"
#include "packages.h"

/* Resolved runtime identity (SPEC.md §3.2/§3.3). */
typedef struct {
    char *pkg_name;
    char *data_dir;
    char *seinfo;
    char *native_lib_dir;

    uid_t uid_field;
    uint32_t app_id;
    int is_app;
    uint32_t effective_user_id;

    uid_t final_uid;
    gid_t final_gid;

    gid_t *file_gids;
    size_t nfile_gids;

    gid_list_t gids; /* final list after merge */
    int groups_resolved;
} identity_t;

void identity_init(identity_t *id);
void identity_free(identity_t *id);

/* Computes uid/gid and copies package metadata. Returns 0 on success, -1 when
 * the resulting uid would overflow uid_t/gid_t (CLI usage error). */
int identity_compute_basic(const package_info_t *pkg, uint64_t user_id, identity_t *id, char **err);

/* Resolves --groups (if any), derives inherent gids and merges them.
 * Returns GROUPS_OK / GROUPS_ERR_SYNTAX / GROUPS_ERR_UNKNOWN. */
int identity_resolve_groups(identity_t *id, const char *spec, int replace_groups, char **err);

#endif /* RUNASX_IDENTITY_H */
