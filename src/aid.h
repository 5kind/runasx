#ifndef RUNASX_AID_H
#define RUNASX_AID_H

#include <string.h>
#include <sys/types.h>

/*
 * 组名与 AID 的权威来源：AOSP 私有头文件。
 * 由 scripts/build_libselinux.sh 随 libselinux 静态库一并交付到
 * prebuilt/selinux/<abi>/include/private/。
 */
#include <private/android_filesystem_config.h>

static inline gid_t aid_lookup(const char *name, int *found)
{
    size_t i;
    *found = 0;
    for (i = 0; i < sizeof(android_ids) / sizeof(android_ids[0]); ++i) {
        if (strcmp(android_ids[i].name, name) == 0) {
            *found = 1;
            return (gid_t)android_ids[i].aid;
        }
    }
    return (gid_t)-1;
}

#endif /* RUNASX_AID_H */
