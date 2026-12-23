/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/mod_overlay.h"

#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"

static const struct {
    const char *key;
    const char *name;
    const char *tier_dir;
    const char *sha256;
} difficulties[] = {
    [TOD_DIFF_BASE] = {"base", "Base", NULL, NULL},
    [TOD_DIFF_EASY] = {
        "easy", "v1.8 Easy", "First Playthrough (Easy)",
        "ea47a0f9ad88ce180de16c65c9f962556bc76ac5a404e7e7e43ee5779a57fb53"
    },
    [TOD_DIFF_MEDIUM] = {
        "medium", "v1.8 Medium", "Second Playthrough (Medium)",
        "e6cd6d2dbe0e28f84cbdda86a94ca28b55611f00b077406efa8d087082eb84d5"
    },
    [TOD_DIFF_HARD] = {
        "hard", "v1.8 Hard", "Third Playthrough (Hard)",
        "58497b9b77dcea6b7c6fdae52c052205deb6d71927089849ba6e19593940e769"
    }
};

static bool valid_difficulty(tod_difficulty diff)
{
    return (unsigned)diff < sizeof difficulties / sizeof difficulties[0];
}

static bool matches_key(const char *s, const char *key)
{
    static const char upper[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    static const char lower[] = "abcdefghijklmnopqrstuvwxyz";

    for (; *s && *key; ++s, ++key) {
        const char *p = strchr(upper, *s);
        if ((p ? lower[p - upper] : *s) != *key)
            return false;
    }
    return *s == *key;
}

bool tod_difficulty_parse(const char *s, tod_difficulty *out)
{
    if (!s || !out)
        return false;
    if (*s >= '0' && *s <= '3' && s[1] == '\0') {
        *out = (tod_difficulty)(*s - '0');
        return true;
    }
    for (size_t i = 0; i < sizeof difficulties / sizeof difficulties[0]; ++i) {
        if (matches_key(s, difficulties[i].key)) {
            *out = (tod_difficulty)i;
            return true;
        }
    }
    return false;
}

const char *tod_difficulty_name(tod_difficulty diff)
{
    return valid_difficulty(diff) ? difficulties[diff].name : NULL;
}

const char *tod_difficulty_tier_dir(tod_difficulty diff)
{
    return valid_difficulty(diff) ? difficulties[diff].tier_dir : NULL;
}

const char *tod_difficulty_expected_sha256(tod_difficulty diff)
{
    return valid_difficulty(diff) ? difficulties[diff].sha256 : NULL;
}

static bool has_parent_segment(const char *path)
{
    while (*path) {
        size_t len = strcspn(path, "/");
        if (len == 2 && path[0] == '.' && path[1] == '.')
            return true;
        path += len;
        if (*path)
            ++path;
    }
    return false;
}

/* The expected digests are fixed lowercase hex strings. */
static unsigned hex_nibble(char c)
{
    static const char digits[] = "0123456789abcdef";
    return (unsigned)(strchr(digits, c) - digits);
}

int tod_mod_overlay_resolve_and_verify(const char *mod_dir, tod_difficulty diff,
                                       char *out_lot_path, size_t out_cap,
                                       uint8_t out_sha256[32])
{
    if (out_lot_path && out_cap)
        out_lot_path[0] = '\0';
    if (diff == TOD_DIFF_BASE) {
        if (out_sha256)
            memset(out_sha256, 0, 32);
        return 0;
    }

    const char *tier = tod_difficulty_tier_dir(diff);
    if (!tier || !mod_dir || !*mod_dir || has_parent_segment(mod_dir) ||
        !out_lot_path || !out_cap)
        return -1;

    size_t dir_len = strlen(mod_dir);
    while (dir_len > 1 && mod_dir[dir_len - 1] == '/')
        --dir_len;
    size_t prefix_len = dir_len + (mod_dir[dir_len - 1] != '/');
    static const char filename[] = "Patch3.lot";
    size_t tier_len = strlen(tier);
    size_t suffix_size = tier_len + 1 + sizeof filename;
    if (prefix_len > SIZE_MAX - suffix_size)
        return -1;
    char *candidate = malloc(prefix_len + suffix_size);
    if (!candidate)
        return -1;

    memcpy(candidate, mod_dir, dir_len);
    if (prefix_len > dir_len)
        candidate[dir_len] = '/';
    memcpy(candidate + prefix_len, tier, tier_len);
    candidate[prefix_len + tier_len] = '/';
    memcpy(candidate + prefix_len + tier_len + 1, filename, sizeof filename);

    uint8_t digest[32];
    size_t path_size = prefix_len + suffix_size;
    bool hashed = tod_platform_sha256_file(candidate, digest);
    if (!hashed) {
        memcpy(candidate + prefix_len, filename, sizeof filename);
        path_size = prefix_len + sizeof filename;
        hashed = tod_platform_sha256_file(candidate, digest);
    }

    const char *hex = tod_difficulty_expected_sha256(diff);
    uint8_t expected[32];
    for (size_t i = 0; i < sizeof expected; ++i)
        expected[i] = (uint8_t)((hex_nibble(hex[2 * i]) << 4) |
                                hex_nibble(hex[2 * i + 1]));

    int result = -1;
    if (hashed && path_size <= out_cap &&
        memcmp(digest, expected, sizeof digest) == 0) {
        memcpy(out_lot_path, candidate, path_size);
        if (out_sha256)
            memcpy(out_sha256, digest, sizeof digest);
        result = 0;
    }
    free(candidate);
    return result;
}
