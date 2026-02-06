#ifndef LVGL_PORT_H
#define LVGL_PORT_H

#ifdef __cplusplus
extern "C" {
#endif

void lvgl_port_init(void);
void ui_update_status(const char *ip, const char *status);

#ifdef __cplusplus
}
#endif

#endif
