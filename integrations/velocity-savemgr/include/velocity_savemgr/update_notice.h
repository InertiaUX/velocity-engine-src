#ifndef VELOCITY_SAVEMGR_UPDATE_NOTICE_H
#define VELOCITY_SAVEMGR_UPDATE_NOTICE_H

#include <stddef.h>

#define VSM_UPDATE_NOTICE_URL "https://api.github.com/repos/InertiaUX/velocity-engine/releases/latest"
#define VSM_UPDATE_NOTICE_PATH "/data/velocity/update-notice"

/* 1 when remote is a strictly newer vX.Y.Z or X.Y.Z version. */
int vsm_update_version_newer(const char *remote, const char *local);

/* Copies the tag_name value, including a leading v. Returns 0 when one is present. */
int vsm_update_tag_from_body(const char *body, char *out, size_t out_sz);

/* 1 when path already records this exact tag. */
int vsm_update_tag_seen(const char *path, const char *tag);
int vsm_update_remember_tag(const char *path, const char *tag);

/*
 * 1 when message should be shown, 0 when this build is current or the tag was
 * already shown, -1 when the response cannot be read. Does not write the seen file.
 */
int vsm_update_notice_decide(const char *body, int status, const char *local_version, const char *seen_path,
                             char *message, size_t message_sz);

/* Fetches the public latest release. Toasts once per newer tag on the console. */
int vsm_update_notice_check(const char *seen_path);

/* Console only. Host builds return without starting a thread. */
void vsm_update_notice_start(void);

#endif
