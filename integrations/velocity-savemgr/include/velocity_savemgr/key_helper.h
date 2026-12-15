#ifndef VELOCITY_SAVEMGR_KEY_HELPER_H
#define VELOCITY_SAVEMGR_KEY_HELPER_H

#include <stddef.h>
#include <stdint.h>

/*
 * Resident Velocity key helper for Data Transfer pairing.
 *
 * Desktop speaks the VLCY contract: request is magic, version, and the two
 * 16-byte handshake values. A success reply is magic, status 0, then the
 * send key, receive key, send nonce, and receive nonce. Keys are never logged.
 *
 * This is a short local request beside the manager. It is not a save job and
 * it does not wait behind the job queue. Host preview does not start it.
 */

#define VSM_KEY_HELPER_PORT 8887u
#define VSM_KEY_HELPER_KEYS 40u

typedef int (*vsm_key_derive_fn)(const uint8_t client[16], const uint8_t server[16],
                                 uint8_t keys[VSM_KEY_HELPER_KEYS], char *why, size_t why_sz);

/* Console derivation. Host builds return -1 and leave keys unread. */
int vsm_console_derive_keys(const uint8_t client[16], const uint8_t server[16],
                            uint8_t keys[VSM_KEY_HELPER_KEYS], char *why, size_t why_sz);

int vsm_key_helper_start(void);
int vsm_key_helper_start_on(unsigned port, vsm_key_derive_fn derive);
void vsm_key_helper_stop(void);
int vsm_key_helper_listening(void);
int vsm_key_helper_derive_ready(void);
unsigned vsm_key_helper_port(void);

#endif
