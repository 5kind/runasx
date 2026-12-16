#ifndef RUNASX_AID_H
#define RUNASX_AID_H

#include <grp.h>
#include <sys/types.h>

/*
 * Android 8+ no longer exports android_ids[] from the private AOSP header;
 * bionic generates the AID name table internally and exposes it via getgrnam().
 */
static inline gid_t aid_lookup(const char *name, int *found)
{
    struct group *grp;
    *found = 0;
    grp = getgrnam(name);
    if (!grp) return (gid_t)-1;
    *found = 1;
    return grp->gr_gid;
}

#endif /* RUNASX_AID_H */
