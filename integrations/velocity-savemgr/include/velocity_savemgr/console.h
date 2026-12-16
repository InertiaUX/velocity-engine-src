#ifndef VELOCITY_SAVEMGR_CONSOLE_H
#define VELOCITY_SAVEMGR_CONSOLE_H

#include <stddef.h>

int vsm_console_run(void);
int vsm_detect_lan_ip(char *out, size_t out_sz);
void vsm_manager_log(const char *line);
void vsm_console_notify(const char *message);
void vsm_manager_status(const char *state, const char *detail);
void vsm_manager_install_crash_handlers(void);

/* Process identity. instance_id is random for each process start. */
const char *vsm_manager_instance_id(void);
const char *vsm_manager_build_id(void);
void vsm_manager_identity_reset(void);

/* 0 when the port is free or the old Velocity manager agreed to stop and did.
 * -1 when another program holds the port, -2 when the old manager is busy or
 * cannot be asked to stop, -3 when it agreed but the port stayed open. */
int vsm_manager_takeover(const char *host, unsigned port);
const char *vsm_manager_takeover_message(int rc);

#endif
