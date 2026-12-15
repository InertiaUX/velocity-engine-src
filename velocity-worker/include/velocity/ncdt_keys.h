#ifndef VELOCITY_NCDT_KEYS_H
#define VELOCITY_NCDT_KEYS_H

#include <stddef.h>
#include <stdint.h>

/*
 * Local Data Transfer session-key derivation on a jailbroken PS5.
 *
 * Public device facts: the console exposes /dev/ncdt for the ncdt secure
 * module (80021017). The request uses a 0x4c-byte buffer and ioctl
 * 0xc04c4e03. Handshake values go in at offsets 0 and 16. On success the
 * 40-byte key blob is at offset 0x20 and a status word is at 0x48.
 *
 * These are interop facts. This file is Velocity-owned code. It does not
 * copy another project's source, and it does not call a remote oracle.
 */

#ifdef VELOCITY_PLATFORM_PS5_BUILD
int vsm_console_derive_keys(const uint8_t client[16], const uint8_t server[16], uint8_t keys[40],
                            char *why, size_t why_sz);
#endif

#endif
