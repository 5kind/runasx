#include "identity.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "aid.h"
#include "util.h"

void identity_init(identity_t *id) {
    memset(id, 0, sizeof(*id));
}

void identity_free(identity_t *id) {
    if (!id) {
        return;
    }
    free(id->pkg_name);
    free(id->data_dir);
    free(id->seinfo);
    free(id->native_lib_dir);
    free(id->file_gids);
    gid_list_free(&id->gids);
    memset(id, 0, sizeof(*id));
}

int identity_compute_basic(const package_info_t *pkg, uint64_t user_id, identity_t *id, char **err) {
    identity_init(id);
    id->pkg_name = xstrdup(pkg->name);
    id->data_dir = xstrdup(pkg->data_dir);
    id->seinfo = xstrdup(pkg->seinfo);
    id->native_lib_dir = pkg->native_lib_dir ? xstrdup(pkg->native_lib_dir) : NULL;
    id->uid_field = pkg->uid_field;
    id->app_id = (uint32_t)(pkg->uid_field % 100000u);
    id->is_app = id->app_id >= AID_APP_START && id->app_id <= AID_APP_END;

    if (pkg->ngids > 0) {
        id->file_gids = xmalloc(pkg->ngids * sizeof(*id->file_gids));
        memcpy(id->file_gids, pkg->gids, pkg->ngids * sizeof(*id->file_gids));
        id->nfile_gids = pkg->ngids;
    }

    if (id->is_app) {
        id->effective_user_id = (uint32_t)user_id;
        uint64_t final = user_id * 100000ULL + id->app_id;
        if (user_id > UINT32_MAX || final > UINT32_MAX) {
            set_error(err, "--user value out of uid range");
            identity_free(id);
            return -1;
        }
        id->final_uid = (uid_t)final;
        id->final_gid = (gid_t)final;
    } else {
        /* System shared uid and other non-app ranges ignore --user entirely. */
        id->effective_user_id = 0;
        id->final_uid = pkg->uid_field;
        id->final_gid = (gid_t)pkg->uid_field;
    }
    gid_list_init(&id->gids);
    id->groups_resolved = 0;
    return 0;
}

int identity_resolve_groups(identity_t *id, const char *spec, int replace_groups, char **err) {
    gid_list_t custom;
    gid_list_init(&custom);
    if (spec != NULL) {
        int rr = groups_spec_resolve(spec, &custom, err);
        if (rr != GROUPS_OK) {
            return rr;
        }
    }

    gid_list_t inherent;
    gid_list_init(&inherent);
    for (size_t i = 0; i < id->nfile_gids; i++) {
        gid_list_push_unique(&inherent, id->file_gids[i]);
    }
    uint32_t user_base = id->effective_user_id * (uint32_t)AID_USER_OFFSET;
    gid_list_push_unique(&inherent, (gid_t)(user_base + AID_EVERYBODY));
    if (id->is_app) {
        uint32_t index = id->app_id - AID_APP_START;
        gid_list_push_unique(&inherent, (gid_t)(user_base + AID_CACHE_GID_START + index));
        gid_list_push_unique(&inherent, (gid_t)(AID_SHARED_GID_START + index));
    }

    gid_list_t final;
    gid_list_init(&final);
    if (!replace_groups) {
        for (size_t i = 0; i < inherent.count; i++) {
            gid_list_push_unique(&final, inherent.items[i]);
        }
    }
    for (size_t i = 0; i < custom.count; i++) {
        gid_list_push_unique(&final, custom.items[i]);
    }

    gid_list_free(&inherent);
    gid_list_free(&custom);
    gid_list_free(&id->gids);
    id->gids = final;
    id->groups_resolved = 1;
    return GROUPS_OK;
}
