#ifndef TOD_SIM_ORIG_SAVE_H
#define TOD_SIM_ORIG_SAVE_H

#include "sim/game.h"

enum { TOD_ORIG_SAVE_MAX_BYTES = 2 * 1024 * 1024 };
typedef struct {
    char clan_name[32];
    char level_name[64];
    int32_t gold;
    uint8_t heroes_imported;
    uint8_t unsupported_sections;
    char summary[192];
} tod_orig_save_report;

bool tod_orig_save_import_buf(const uint8_t *buf, size_t len, tod_game *dst,
                              tod_orig_save_report *report);
bool tod_orig_save_import_file(const char *path, tod_game *dst,
                               tod_orig_save_report *report);
#endif
