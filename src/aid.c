#include "aid.h"

#include <string.h>

int aid_lookup_gid(const char *name, uint32_t *out_gid) {
    if (!name || name[0] == '\0') {
        return -1;
    }
    size_t count = sizeof(AID_TABLE) / sizeof(AID_TABLE[0]);
    for (size_t i = 0; i < count; i++) {
        if (strcmp(AID_TABLE[i].name, name) == 0) {
            if (out_gid) {
                *out_gid = AID_TABLE[i].gid;
            }
            return 0;
        }
    }
    return -1;
}
