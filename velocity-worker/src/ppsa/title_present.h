#ifndef VELOCITY_TITLE_PRESENT_H
#define VELOCITY_TITLE_PRESENT_H

#define VELOCITY_TITLE_ID "PPSA11011"
#define VELOCITY_TITLE_EBOOT "/user/app/PPSA11011/eboot.bin"
#define VELOCITY_TITLE_PARAM "/user/appmeta/PPSA11011/param.json"

int v_title_file_present(const char *path);
int v_title_installed_at(const char *eboot_path, const char *param_path);
int v_title_is_installed(void);

#endif
