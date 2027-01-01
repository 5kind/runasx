/* Minimal host stub of libselinux symbols used by report.c (test only). */
#ifndef RUNASX_TEST_STUB_SELINUX_H
#define RUNASX_TEST_STUB_SELINUX_H

#ifdef __cplusplus
extern "C" {
#endif

extern int stub_getcon_fail;

int getcon(char **con);
void freecon(char *con);

#ifdef __cplusplus
}
#endif

#endif
