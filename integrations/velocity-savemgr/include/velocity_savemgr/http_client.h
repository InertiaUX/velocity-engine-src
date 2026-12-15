#ifndef VELOCITY_SAVEMGR_HTTP_CLIENT_H
#define VELOCITY_SAVEMGR_HTTP_CLIENT_H

#include <stddef.h>

int vsm_http_url_allowed(const char *url);
int vsm_http_json_request(const char *url, const char *method, const char *bearer, const char *body,
                          char *out, size_t out_sz, int *status_out);
int vsm_http_download(const char *url, const char *bearer, const char *dest_path, int *status_out,
                      char *sha256_out, size_t sha_sz);
int vsm_http_upload(const char *url, const char *bearer, const char *name, const char *src_path, char *out,
                    size_t out_sz, int *status_out);

#endif
