/*
 * RPMsg console transport for the MicroPython Zephyr port (i.MX8MP M7).
 */

#ifndef MICROPY_PORTS_ZEPHYR_RPMSG_TTY_H
#define MICROPY_PORTS_ZEPHYR_RPMSG_TTY_H

#include <stdbool.h>
#include <stddef.h>

#include "py/mpconfig.h"

#if defined(CONFIG_OPENAMP)

void mpy_rpmsg_start(void);
bool mpy_rpmsg_ready(void);
bool mpy_rpmsg_available(void);
int mpy_rpmsg_getchar(void);
void mpy_rpmsg_write(const char *buf, size_t len);

#else /* !CONFIG_OPENAMP */

static inline void mpy_rpmsg_start(void) {
}
static inline bool mpy_rpmsg_ready(void) {
    return false;
}
static inline bool mpy_rpmsg_available(void) {
    return false;
}
static inline int mpy_rpmsg_getchar(void) {
    return -1;
}
static inline void mpy_rpmsg_write(const char *buf, size_t len) {
    (void)buf;
    (void)len;
}

#endif /* CONFIG_OPENAMP */

#endif /* MICROPY_PORTS_ZEPHYR_RPMSG_TTY_H */
