#include <errno.h>
#include <stdlib.h>
#include <string.h>

/*
 * Link-time wrapper for setcon(): libselinux's selinux_android_setcontext()
 * constructs the context internally and then calls setcon(). Capturing the
 * argument lets runasx report either "<构造失败: reason>" (lookup/check failed
 * before setcon) or the constructed context (setcon itself failed), per
 * SPEC.md §6.1.
 */
char *runasx_captured_ctx = NULL;
int runasx_captured_errno = 0;

extern int __real_setcon(const char *context);

int __wrap_setcon(const char *context) {
    char *copy = context ? strdup(context) : NULL;
    int ret = __real_setcon(context);
    int saved = errno;
    free(runasx_captured_ctx);
    runasx_captured_ctx = copy;
    runasx_captured_errno = (ret == 0) ? 0 : saved;
    errno = saved;
    return ret;
}

/* libselinux (API 29+ libc export) calls this from selinux_android_setcon(). */
int __system_properties_init(void) {
    return 0;
}

/* LOG_EVENT_STRING in the staged AOSP log/log.h maps to this non-NDK liblog symbol. */
int __android_log_bswrite(int tag, const char *payload) {
    (void)tag;
    (void)payload;
    return 0;
}
