#ifndef TOD_SIM_ORIG_SAVE_H
#define TOD_SIM_ORIG_SAVE_H

#include "sim/game.h"

enum { TOD_ORIG_SAVE_MAX_BYTES = 2 * 1024 * 1024 };
enum {
    TOD_ORIG_BIN_LEVEL = 1,
    TOD_ORIG_BIN_CLAN = 2,
    TOD_ORIG_BIN_GOLD = 3,
    TOD_ORIG_BIN_HERO = 4,
    TOD_ORIG_BIN_QUEST = 5,
    TOD_ORIG_BIN_CAMPAIGN = 6,
    TOD_ORIG_BIN_WORLD = 7,
    TOD_ORIG_BIN_DOORS = 8
};
typedef enum {
    TOD_ORIG_SAVE_OK = 0,
    TOD_ORIG_SAVE_ERR_ARGS,
    TOD_ORIG_SAVE_ERR_IO,
    TOD_ORIG_SAVE_ERR_SIZE,
    TOD_ORIG_SAVE_ERR_NATIVE_FORMAT,
    TOD_ORIG_SAVE_ERR_SYNTAX,
    TOD_ORIG_SAVE_ERR_DUPLICATE,
    TOD_ORIG_SAVE_ERR_RANGE,
    TOD_ORIG_SAVE_ERR_TRUNCATED,
    TOD_ORIG_SAVE_ERR_CONFLICT,
    TOD_ORIG_SAVE_ERR_MISSING_REQUIRED,
    TOD_ORIG_SAVE_ERR_UNKNOWN_LEVEL,
    TOD_ORIG_SAVE_ERR_LEVEL_LOAD
} tod_orig_save_status;
enum {
    TOD_ORIG_UNMAPPED_CLAN = 1u << 0,
    TOD_ORIG_UNMAPPED_GOLD = 1u << 1,
    TOD_ORIG_UNMAPPED_QUESTS = 1u << 2,
    TOD_ORIG_UNMAPPED_WORLD = 1u << 3
};
typedef struct {
    char clan_name[32];
    char level_name[64]; /* Reported save level. Changing the live level requires both VFS and INI. */
    int32_t gold;
    uint8_t heroes_imported;
    uint8_t unsupported_sections;
    char summary[192];
    uint8_t quests_imported;
    bool gold_imported;
    bool world_imported;
    bool is_binary;
    tod_orig_save_status status;
    size_t error_offset; /* Text line (1-based), binary record byte (0-based), or EOF. */
} tod_orig_save_report;

/* Buffers starting with "TODS" return TOD_ORIG_SAVE_ERR_NATIVE_FORMAT.
 * "TODB0001" + le32(payload_len) + le32(fnv1a32(payload)) headers parse as
 * strict TLV records (uint8_t tag, uint16_t len, payload[len]) covering level,
 * clan, gold, heroes (uint8_t class_id + 7*le32), quests, campaign, world, and
 * doors; hero records contain zero ASCII name strings. Other buffers with a
 * NUL byte use the legacy heuristic level-and-hero scanner (Citadel1_Shrine,
 * Wilder, Cave, and ASCII/UTF-16LE hero records), reporting clan, gold, quest,
 * and world sections as unmapped. NUL-free buffers without "TODB0001" parse
 * as INI text ([Clan], [Hero.<Class>], [Quests], [World]).
 * Unknown INI sections or TLV tags fail with TOD_ORIG_SAVE_ERR_SYNTAX;
 * unsupported_sections reports absent optional sections. */
bool tod_orig_save_import_buf(const uint8_t *buf, size_t len, tod_game *dst,
                              tod_orig_save_report *report);
bool tod_orig_save_import_file(const char *path, tod_game *dst,
                               tod_orig_save_report *report);
#endif
