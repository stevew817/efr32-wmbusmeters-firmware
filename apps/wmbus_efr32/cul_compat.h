/*
 * Opt-in culfw emulation (COMPAT=CUL), so a stock wmbusmeters can use the
 * stick as a "cul" device before the protocol v2 driver is upstream.
 */
#ifndef CUL_COMPAT_H
#define CUL_COMPAT_H

#include <stdbool.h>

/* COMPAT=CUL / COMPAT=V2. Prints OK at the old baud, then switches. */
void cul_compat_enter(void);
void cul_compat_leave(void);

bool cul_compat_active(void);

/* In CUL mode: handles culfw commands (V, brc, brt, brs, Xnn). */
bool cul_compat_handle(const char *line);

#endif /* CUL_COMPAT_H */
