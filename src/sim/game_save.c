#include "sim/game.h"
#include "core/sha256.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

void tod_game_push_msg(tod_game *g, const char *msg)
{
    if (!g || !msg)
        return;

    char *slot = g->messages[g->msg_head % TOD_GAME_MAX_MSGS];
    size_t n = 0;
    while (n < sizeof g->messages[0] - 1 && msg[n])
        ++n;
    memmove(slot, msg, n);
    slot[n] = '\0';
    ++g->msg_head;
}

static int64_t clamp(int64_t value, int64_t low, int64_t high)
{
    if (high < low || value < low)
        return low;
    return value > high ? high : value;
}

void tod_game_set_canvas_size(tod_game *g, int32_t canvas_w, int32_t canvas_h)
{
    if (!g)
        return;

    g->canvas_w = (int32_t)clamp(canvas_w, 320, 4096);
    g->canvas_h = (int32_t)clamp(canvas_h, 240, 4096);
    tod_coop_view_for_canvas(&g->coop.view, g->canvas_w, g->canvas_h);

    int32_t bounds[4] = {0, 0, 1536, 1152};
    if (g->level_loaded)
        memcpy(bounds, g->stripped.px_bbox, sizeof bounds);
    g->cam_x = clamp(g->cam_x, bounds[0],
                     bounds[2] - g->coop.view.w / 65536);
    g->cam_y = clamp(g->cam_y, bounds[1],
                     bounds[3] - g->coop.view.h / 65536);
}

bool tod_game_world_blocked(const tod_game *g, int32_t px, int32_t py)
{
    if (!g)
        return true;
    if (g->level_loaded) {
        if (!g->has_walk ||
            tod_world_walk_world_blocked(&g->walk, &g->stripped, px, py))
            return true;
        return tod_world_lex_emlt_blocked(&g->lex, g->emlt_opened,
                                          sizeof g->emlt_opened / sizeof g->emlt_opened[0],
                                          px, py, NULL);
    }
    return px < 64 || px > 1536 || py < 64 || py > 1152 ||
           (px >= 580 && px <= 680 && py >= 380 && py <= 480);
}

enum {
    PATH_STEP = 24,
    PATH_RADIUS = 30,
    PATH_SIDE = 2 * PATH_RADIUS + 1,
    PATH_NODES = PATH_SIDE * PATH_SIDE,
    PATH_EXPANSIONS = 1600
};

typedef struct {
    uint16_t cost;  /* Zero means unseen. The start has cost 1. */
    int16_t parent;
    uint16_t heap_pos;  /* One-based, zero when outside the heap. */
} path_node;

typedef struct {
    path_node nodes[PATH_NODES];
    uint32_t stamps[PATH_NODES];
    uint32_t generation;
    union {
        uint16_t heap[PATH_NODES];
        uint16_t route[PATH_NODES];
    };
    uint16_t heap_sz;
} path_scratch;

static bool point_open(const tod_game *g, int64_t x, int64_t y)
{
    return x >= INT32_MIN && x <= INT32_MAX &&
           y >= INT32_MIN && y <= INT32_MAX &&
           !tod_game_world_blocked(g, (int32_t)x, (int32_t)y);
}

static bool nudge_goal(const tod_game *g, tod_game_waypoint *goal)
{
    if (point_open(g, goal->x, goal->y))
        return true;

    int best = 10;
    tod_game_waypoint nearest = *goal;
    for (int dy = -3; dy <= 3; ++dy) {
        for (int dx = -3; dx <= 3; ++dx) {
            int distance = dx * dx + dy * dy;
            int64_t x = (int64_t)goal->x + dx * PATH_STEP;
            int64_t y = (int64_t)goal->y + dy * PATH_STEP;
            if (distance < best && point_open(g, x, y)) {
                best = distance;
                nearest = (tod_game_waypoint){(int32_t)x, (int32_t)y};
            }
        }
    }
    *goal = nearest;
    return best < 10;
}

/* Match the pixel steps and diagonal shoulder checks used by movement. */
static bool segment_open(const tod_game *g, int64_t x, int64_t y,
                         int64_t tx, int64_t ty)
{
    if (!point_open(g, x, y) || !point_open(g, tx, ty))
        return false;

    const int64_t dx = llabs(tx - x), dy = -llabs(ty - y);
    const int64_t sx = x < tx ? 1 : -1;
    const int64_t sy = y < ty ? 1 : -1;
    int64_t err = dx + dy;
    while (x != tx || y != ty) {
        const int64_t twice_err = 2 * err;
        int64_t nx = x, ny = y;
        if (twice_err >= dy) {
            err += dy;
            nx += sx;
        }
        if (twice_err <= dx) {
            err += dx;
            ny += sy;
        }
        if (!point_open(g, nx, ny))
            return false;
        if (nx != x && ny != y && (!point_open(g, nx, y) || !point_open(g, x, ny)))
            return false;
        x = nx;
        y = ny;
    }
    return true;
}

static int path_heuristic(int node, int goal)
{
    int dx = abs(node % PATH_SIDE - goal % PATH_SIDE);
    int dy = abs(node / PATH_SIDE - goal / PATH_SIDE);
    return 10 * (dx + dy) - 6 * (dx < dy ? dx : dy);
}

static bool path_heap_less(const path_scratch *scratch, int a, int b, int goal)
{
    int ah = path_heuristic(a, goal), bh = path_heuristic(b, goal);
    int af = scratch->nodes[a].cost + ah, bf = scratch->nodes[b].cost + bh;
    if (af != bf)
        return af < bf;
    return ah != bh ? ah < bh : a < b;
}

static void path_heap_set(path_scratch *scratch, int pos, uint16_t node)
{
    scratch->heap[pos] = node;
    scratch->nodes[node].heap_pos = (uint16_t)(pos + 1);
}

static void path_heap_raise(path_scratch *scratch, uint16_t node, int goal)
{
    int pos = scratch->nodes[node].heap_pos;
    pos = pos ? pos - 1 : scratch->heap_sz++;
    while (pos > 0) {
        int parent = (pos - 1) / 2;
        uint16_t other = scratch->heap[parent];
        if (!path_heap_less(scratch, node, other, goal))
            break;
        path_heap_set(scratch, pos, other);
        pos = parent;
    }
    path_heap_set(scratch, pos, node);
}

static int path_heap_pop(path_scratch *scratch, int goal)
{
    uint16_t first = scratch->heap[0];
    int size = --scratch->heap_sz;
    scratch->nodes[first].heap_pos = 0;
    if (size == 0)
        return first;

    uint16_t last = scratch->heap[size];
    int pos = 0;
    for (int child = 1; child < size; child = 2 * pos + 1) {
        if (child + 1 < size &&
            path_heap_less(scratch, scratch->heap[child + 1], scratch->heap[child], goal))
            ++child;
        uint16_t other = scratch->heap[child];
        if (!path_heap_less(scratch, other, last, goal))
            break;
        path_heap_set(scratch, pos, other);
        pos = child;
    }
    path_heap_set(scratch, pos, last);
    return first;
}

static int rounded_cell(int64_t offset)
{
    return (int)((offset + (offset < 0 ? -PATH_STEP / 2 : PATH_STEP / 2)) /
                 PATH_STEP);
}

int tod_game_find_path(const tod_game *g, int32_t sx, int32_t sy,
                       int32_t tx, int32_t ty, tod_game_waypoint *out_pts,
                       size_t max_pts, size_t *out_len)
{
    if (!out_len)
        return -1;
    *out_len = 0;
    tod_game_waypoint goal = {tx, ty};
    if (!g || !out_pts || !max_pts || !point_open(g, sx, sy) ||
        !nudge_goal(g, &goal))
        return -1;

    int64_t dx = (int64_t)goal.x - sx;
    int64_t dy = (int64_t)goal.y - sy;
    if (llabs(dx) > (PATH_SIDE - 1) * PATH_STEP ||
        llabs(dy) > (PATH_SIDE - 1) * PATH_STEP)
        return -1;
    if (segment_open(g, sx, sy, goal.x, goal.y)) {
        out_pts[0] = goal;
        *out_len = 1;
        return 0;
    }

    int gx = rounded_cell(dx), gy = rounded_cell(dy);
    if (abs(gx) > PATH_SIDE - 1 || abs(gy) > PATH_SIDE - 1)
        return -1;
    int start_x = PATH_RADIUS - gx / 2;
    int start_y = PATH_RADIUS - gy / 2;
    int start = start_y * PATH_SIDE + start_x;
    int end = (start_y + gy) * PATH_SIDE + start_x + gx;
    if (start == end)
        return -1;

    static _Thread_local path_scratch storage;
    path_scratch *scratch = &storage;
    if (++scratch->generation == 0) {
        memset(scratch->stamps, 0, sizeof scratch->stamps);
        scratch->generation = 1;
    }
    scratch->heap_sz = 0;
    path_node *nodes = scratch->nodes;
    nodes[start] = (path_node){0};
    scratch->stamps[start] = scratch->generation;
    nodes[start].cost = 1;
    path_heap_raise(scratch, (uint16_t)start, end);
    for (int expanded = 0; expanded < PATH_EXPANSIONS && scratch->heap_sz; ++expanded) {
        int current = path_heap_pop(scratch, end);
        if (current == end) {
            uint16_t *route = scratch->route;
            size_t count = 0;
            for (int i = end; i != start; i = nodes[i].parent)
                route[count++] = (uint16_t)i;

            /* Keep consecutive turns and include the goal when the route fits. */
            size_t turns = 0;
            int prev = start;
            for (size_t i = count; i > 0; --i) {
                int here = route[i - 1];
                int next = i > 1 ? route[i - 2] : here;
                if (here == end || next == end || here - prev != next - here)
                    ++turns;
                prev = here;
            }
            size_t used = 0;
            prev = start;
            for (size_t i = count; i > 0 && used < max_pts; --i) {
                int here = route[i - 1];
                int next = i > 1 ? route[i - 2] : here;
                if (here != end && (next == end || here - prev != next - here)) {
                    out_pts[used++] = (tod_game_waypoint){
                        (int32_t)((int64_t)sx + (here % PATH_SIDE - start_x) * PATH_STEP),
                        (int32_t)((int64_t)sy + (here / PATH_SIDE - start_y) * PATH_STEP)
                    };
                }
                prev = here;
            }
            if (turns <= max_pts)
                out_pts[used++] = goal;
            *out_len = used;
            return 0;
        }

        int cx = current % PATH_SIDE, cy = current / PATH_SIDE;
        int64_t px = (int64_t)sx + (cx - start_x) * PATH_STEP;
        int64_t py = (int64_t)sy + (cy - start_y) * PATH_STEP;
        for (int y = cy - 1; y <= cy + 1; ++y) {
            for (int x = cx - 1; x <= cx + 1; ++x) {
                if (x < 0 || x >= PATH_SIDE || y < 0 || y >= PATH_SIDE)
                    continue;
                int next = y * PATH_SIDE + x;
                if (scratch->stamps[next] != scratch->generation) {
                    nodes[next] = (path_node){0};
                    scratch->stamps[next] = scratch->generation;
                }
                int cost = nodes[current].cost + (x != cx && y != cy ? 14 : 10);
                /* A seen node outside the heap has already been expanded. */
                if (nodes[next].cost &&
                    (!nodes[next].heap_pos || nodes[next].cost <= cost))
                    continue;

                int64_t nx = next == end ? goal.x : (int64_t)sx + (x - start_x) * PATH_STEP;
                int64_t ny = next == end ? goal.y : (int64_t)sy + (y - start_y) * PATH_STEP;
                if (!segment_open(g, px, py, nx, ny))
                    continue;
                nodes[next].cost = (uint16_t)cost;
                nodes[next].parent = (int16_t)current;
                path_heap_raise(scratch, (uint16_t)next, end);
            }
        }
    }
    return -1;
}

/* Fixed save strings reserve the final byte for the terminator. */
static size_t save_string_length(const char *s, size_t cap)
{
    size_t n = 0;
    while (n < cap - 1 && s[n])
        ++n;
    return n;
}

enum {
    SAVE_HEADER_SIZE = 48,
    SAVE_VERSION_LEGACY = 1,
    SAVE_VERSION_3 = 3,
    SAVE_VERSION_4 = 4,
    SAVE_VERSION_5 = 5,
    SAVE_VERSION_6 = 6,
    SAVE_VERSION_7 = 7,
    SAVE_VERSION_8 = 8,
    SAVE_VERSION_9 = 9,
    SAVE_VERSION_10 = 10,
    SAVE_VERSION_11 = 11,
    SAVE_VERSION_12 = 12,
    SAVE_VERSION_13 = 13,
    SAVE_VERSION_14 = 14,
    SAVE_VERSION_15 = 15,
    SAVE_VERSION_CURRENT = SAVE_VERSION_15
};

typedef struct {
    uint8_t *out;
    const uint8_t *in;
    tod_hasher *hash;
    size_t left;
    bool failed;
    uint32_t version;
} save_cursor;

/* Read, write, or hash one little-endian integer. */
static uint64_t save_word(save_cursor *c, size_t width, uint64_t value)
{
    if (width > c->left) {
        c->failed = true;
        return 0;
    }

    if (c->hash || c->out) {
        uint8_t buf[8];
        uint8_t *bytes = c->hash ? buf : c->out;
        for (size_t i = 0; i < width; ++i)
            bytes[i] = (uint8_t)(value >> (8 * i));
        if (c->hash)
            tod_hasher_bytes(c->hash, buf, width);
        else
            c->out += width;
    } else {
        for (size_t i = 0; i < width; ++i)
            value |= (uint64_t)c->in[i] << (8 * i);
        c->in += width;
    }
    c->left -= width;
    return value;
}

/* Convert wire bits without an out-of-range unsigned-to-signed cast. */
static int64_t save_signed(uint64_t bits, uint64_t max)
{
    uint64_t sign = (max >> 1) + 1;
    return bits < sign ? (int64_t)bits : -1 - (int64_t)(max - bits);
}

static uint64_t save_bounded(save_cursor *c, size_t width, uint64_t value,
                             uint64_t max)
{
    value = save_word(c, width, value);
    if (value > max)
        c->failed = true;
    return value;
}

static void save_string(save_cursor *c, const char *src, char *dst, size_t cap)
{
    if (cap > c->left) {
        c->failed = true;
        return;
    }
    if (c->hash) {
        const uint8_t zeros[32] = {0};
        size_t n = save_string_length(src, cap);
        tod_hasher_bytes(c->hash, src, n);
        for (size_t left = cap - n; left > 0;) {
            size_t chunk = left < sizeof zeros ? left : sizeof zeros;
            tod_hasher_bytes(c->hash, zeros, chunk);
            left -= chunk;
        }
    } else if (c->out) {
        size_t n = save_string_length(src, cap);
        memcpy(c->out, src, n);
        memset(c->out + n, 0, cap - n);
        c->out += cap;
    } else {
        size_t n = save_string_length((const char *)c->in, cap);
        memcpy(dst, c->in, n);
        memset(dst + n, 0, cap - n);
        c->in += cap;
    }
    c->left -= cap;
}

/* The same field order and validation are used in both directions. */
#define SAVE_WORD(field, width) do { \
    if (src) \
        save_word(c, width, (uint64_t)src->field); \
    else \
        dst->field = save_word(c, width, 0); \
} while (0)
#define SAVE_SIGNED(field, width, max) do { \
    if (src) \
        save_word(c, width, (uint64_t)src->field); \
    else \
        dst->field = save_signed(save_word(c, width, 0), max); \
} while (0)
#define SAVE_RANGE(field, width, max) do { \
    if (src) \
        save_bounded(c, width, (uint64_t)src->field, max); \
    else \
        dst->field = save_bounded(c, width, 0, max); \
} while (0)
#define SAVE_GET(field) (src ? src->field : dst->field)
#define SAVE_U8(field) SAVE_WORD(field, 1)
#define SAVE_U16(field) SAVE_WORD(field, 2)
#define SAVE_U32(field) SAVE_WORD(field, 4)
#define SAVE_U64(field) SAVE_WORD(field, 8)
#define SAVE_I8(field) SAVE_SIGNED(field, 1, UINT8_MAX)
#define SAVE_I32(field) SAVE_SIGNED(field, 4, UINT32_MAX)
#define SAVE_I64(field) SAVE_SIGNED(field, 8, UINT64_MAX)
#define SAVE_BOOL(field) SAVE_RANGE(field, 1, 1)
#define SAVE_STR(field) save_string(c, src ? src->field : NULL, \
                                     dst ? dst->field : NULL, sizeof dst->field)

#define SAVE_BOUNDS(field, min_val, max_val) do { \
    const int64_t value = (int64_t)SAVE_GET(field); \
    if (value < (int64_t)(min_val) || value > (int64_t)(max_val)) \
        c->failed = true; \
} while (0)

static bool save_status(save_cursor *c, const tod_status_effects *src, tod_status_effects *dst)
{
    SAVE_U16(burn_ticks); SAVE_I32(burn_dmg);
    SAVE_U16(freeze_ticks); SAVE_U16(shock_ticks); SAVE_U16(terror_ticks);
    SAVE_U16(shield_ticks); SAVE_I32(shield_power);
    SAVE_U16(reflect_ticks); SAVE_U8(reflect_pct); SAVE_U16(haste_ticks);
    for (size_t i = 0; i < TOD_ELEM_COUNT; ++i) SAVE_I8(resist[i]);
    SAVE_U8(burn_owner);
    if (c->hash && (src->poison_ticks || src->poison_dmg || src->poison_owner)) {
        save_word(c, 4, UINT32_C(0x504f4953)); /* Poison state. */
        SAVE_U16(poison_ticks); SAVE_I32(poison_dmg); SAVE_U8(poison_owner);
    } else if (c->version >= SAVE_VERSION_13 && !c->hash) {
        SAVE_U16(poison_ticks); SAVE_I32(poison_dmg); SAVE_U8(poison_owner);
    }
    return !c->failed;
}

static bool save_actor_array(save_cursor *c, const tod_game_actor *src_array,
                             tod_game_actor *dst_array, size_t count,
                             size_t *dst_count)
{
    const int64_t FP_MAX = INT64_C(1048576) * 65536;

    count = save_bounded(c, 4, count, TOD_GAME_MAX_ACTORS);
    if (c->failed)
        return false;
    if (dst_count)
        *dst_count = count;
    for (size_t i = 0; i < count; ++i) {
        const tod_game_actor *src = src_array ? &src_array[i] : NULL;
        tod_game_actor *dst = dst_array ? &dst_array[i] : NULL;
        SAVE_BOOL(active);
        SAVE_BOOL(alive);
        SAVE_BOOL(hostile);
        SAVE_STR(id);
        SAVE_STR(display_name);
        SAVE_I64(x);
        SAVE_BOUNDS(x, -FP_MAX, FP_MAX);
        SAVE_I64(y);
        SAVE_BOUNDS(y, -FP_MAX, FP_MAX);
        SAVE_I64(spawn_x);
        SAVE_BOUNDS(spawn_x, -FP_MAX, FP_MAX);
        SAVE_I64(spawn_y);
        SAVE_BOUNDS(spawn_y, -FP_MAX, FP_MAX);
        SAVE_RANGE(facing, 1, 7);
        SAVE_RANGE(anim, 4, TOD_ANIM_DEATH);
        SAVE_U16(anim_tick);
        SAVE_U16(attack_cd);
        SAVE_U16(hit_stun);
        SAVE_I32(hp);
        SAVE_I32(max_hp);
        SAVE_BOUNDS(max_hp, 1, 10000000);
        SAVE_BOUNDS(hp, 0, SAVE_GET(max_hp));
        SAVE_I32(dmg_min);
        SAVE_BOUNDS(dmg_min, 0, 1000000);
        SAVE_I32(dmg_max);
        SAVE_BOUNDS(dmg_max, SAVE_GET(dmg_min), 1000000);
        SAVE_I32(speed_px);
        SAVE_BOUNDS(speed_px, 0, 64);
        SAVE_I32(range_px);
        SAVE_BOUNDS(range_px, 0, 2048);
        SAVE_U16(attack_hit_frame);
        SAVE_BOOL(attack_did_hit);
        SAVE_U32(xp_reward);
        if (c->version >= SAVE_VERSION_3 || c->hash) {
            SAVE_U32(affix_mask);
            SAVE_RANGE(elite_tier, 1, 2);
            SAVE_STR(affix_label);
        }
        if (c->version >= SAVE_VERSION_10) { SAVE_RANGE(boss_phase, 1, 2); }
        else if (dst) dst->boss_phase = 0;
        if (c->version >= SAVE_VERSION_8) {
            if (!save_status(c, src ? &src->status : NULL, dst ? &dst->status : NULL)) return false;
            SAVE_U16(spell_cd);
        } else if (dst) {
            dst->status = (tod_status_effects){0};
            dst->spell_cd = 0;
        }
    }
    return !c->failed;
}

static bool save_loot_array(save_cursor *c, const tod_game_loot *src_array,
                            tod_game_loot *dst_array)
{
    const int64_t COORD_MAX = INT64_C(1048576);

    const bool extended = c->version >= SAVE_VERSION_3 || c->hash;

    /* Each slot has a presence byte, followed by its fields when used. */
    for (size_t i = 0; i < TOD_GAME_MAX_LOOT; ++i) {
        const tod_game_loot *src = src_array ? &src_array[i] : NULL;
        tod_game_loot *dst = dst_array ? &dst_array[i] : NULL;
        if (dst)
            *dst = (tod_game_loot){.codex_id = extended ? 0 : UINT8_MAX};
        SAVE_BOOL(active);
        if (!SAVE_GET(active))
            continue;
        SAVE_RANGE(kind, 4, extended ? (c->version >= SAVE_VERSION_13 ? TOD_LOOT_RESTORATIVE : TOD_LOOT_UBER_FRAGMENT) : TOD_LOOT_ARMOR);
        SAVE_I32(x);
        SAVE_BOUNDS(x, -COORD_MAX, COORD_MAX);
        SAVE_I32(y);
        SAVE_BOUNDS(y, -COORD_MAX, COORD_MAX);
        SAVE_I32(amount);
        SAVE_BOUNDS(amount, 0, 1000000);
        SAVE_I32(value);
        SAVE_BOUNDS(value, 0, 1000000);
        SAVE_STR(name);
        if (extended) {
            SAVE_I32(bonus_dmg);
            SAVE_BOUNDS(bonus_dmg, -1000000, 1000000);
            SAVE_I32(bonus_arm);
            SAVE_BOUNDS(bonus_arm, -1000000, 1000000);
            SAVE_RANGE(rarity, 1, TOD_RARITY_COMPONENT);
            SAVE_U32(waystone_depth);
            SAVE_U8(codex_id);
            SAVE_STR(affix_tag);
            if ((SAVE_GET(rarity) == TOD_RARITY_WAYSTONE) !=
                (SAVE_GET(waystone_depth) != 0) ||
                (SAVE_GET(codex_id) >= TOD_ENDGAME_CODEX_MAX &&
                 SAVE_GET(codex_id) != UINT8_MAX))
                c->failed = true;
        } else if (dst && dst->active) {
            dst->bonus_dmg = (dst->kind == TOD_LOOT_SWORD || dst->kind == TOD_LOOT_BOW) ?
                             dst->value : 0;
            dst->bonus_arm = (dst->kind == TOD_LOOT_ARMOR) ? dst->value : 0;
        }
        if (c->version >= SAVE_VERSION_12 || c->hash) {
            SAVE_RANGE(equip_slot, 1, TOD_EQUIP_SLOT_COUNT - 1);
            SAVE_RANGE(req_str, 2, INT16_MAX);
            SAVE_RANGE(req_dex, 2, INT16_MAX);
            SAVE_RANGE(req_level, 2, INT16_MAX);
        } else if (dst) {
            dst->equip_slot = dst->kind == TOD_LOOT_ARMOR ? TOD_SLOT_BODY : TOD_SLOT_WEAPON;
        }
    }
    return !c->failed;
}

static bool save_entrances(save_cursor *c, const tod_endgame_entrance *src_array,
                           tod_endgame_entrance *dst_array, size_t src_count,
                           size_t *dst_count)
{
    const int64_t COORD_MAX = INT64_C(1048576);
    size_t count = save_bounded(c, 4, src_count, TOD_ENDGAME_ENTRANCES_MAX);
    if (c->failed)
        return false;
    if (dst_count)
        *dst_count = count;
    for (size_t i = 0; i < count; ++i) {
        const tod_endgame_entrance *src = src_array ? &src_array[i] : NULL;
        tod_endgame_entrance *dst = dst_array ? &dst_array[i] : NULL;
        SAVE_BOOL(active);
        SAVE_RANGE(kind, 4, TOD_ENTRANCE_UBER);
        SAVE_I32(x);
        SAVE_BOUNDS(x, -COORD_MAX, COORD_MAX);
        SAVE_I32(y);
        SAVE_BOUNDS(y, -COORD_MAX, COORD_MAX);
        SAVE_STR(label);
        /* Either destination field may be empty. */
        SAVE_STR(dest_level);
        SAVE_STR(dest_point);
        SAVE_U32(target_depth);
        SAVE_U64(seed);
    }
    return !c->failed;
}

static bool save_props(save_cursor *c, const tod_endgame_prop *src_array,
                       tod_endgame_prop *dst_array, size_t src_count, size_t *dst_count)
{
    const int64_t COORD_MAX = INT64_C(1048576);
    size_t count = save_bounded(c, 4, src_count, TOD_ENDGAME_PROPS_MAX);
    if (c->failed)
        return false;
    if (dst_count)
        *dst_count = count;
    for (size_t i = 0; i < count; ++i) {
        const tod_endgame_prop *src = src_array ? &src_array[i] : NULL;
        tod_endgame_prop *dst = dst_array ? &dst_array[i] : NULL;
        SAVE_BOOL(active);
        SAVE_BOOL(used);
        SAVE_RANGE(kind, 4, TOD_PROP_CUBE_ALTAR);
        SAVE_I32(x);
        SAVE_BOUNDS(x, -COORD_MAX, COORD_MAX);
        SAVE_I32(y);
        SAVE_BOUNDS(y, -COORD_MAX, COORD_MAX);
        SAVE_STR(label);
    }
    return !c->failed;
}

static bool save_level_state(save_cursor *c, const tod_game_level_state *src,
                             tod_game_level_state *dst)
{
    const bool extended = c->version >= SAVE_VERSION_4 || c->hash;
    SAVE_BOOL(used);
    if (!SAVE_GET(used))
        c->failed = true;
    SAVE_STR(level_name);
    if (!save_actor_array(c, src ? src->actors : NULL, dst ? dst->actors : NULL,
                          src ? src->actor_count : 0, dst ? &dst->actor_count : NULL) ||
        !save_loot_array(c, src ? src->loot : NULL, dst ? dst->loot : NULL))
        return false;
    bool ok = true;
    if (extended) {
        SAVE_BOOL(has_endgame_features);
        if (SAVE_GET(has_endgame_features))
            ok = save_entrances(c, src ? src->entrances : NULL, dst ? dst->entrances : NULL,
                                src ? src->entrance_count : 0, dst ? &dst->entrance_count : NULL) &&
                 save_props(c, src ? src->props : NULL, dst ? dst->props : NULL,
                            src ? src->prop_count : 0, dst ? &dst->prop_count : NULL);
    }
    if (!extended || !SAVE_GET(has_endgame_features)) {
        if (dst) {
            dst->has_endgame_features = false;
            dst->entrance_count = dst->prop_count = 0;
            memset(dst->entrances, 0, sizeof dst->entrances);
            memset(dst->props, 0, sizeof dst->props);
        }
    }
    if (!ok)
        return false;
    if (c->version >= SAVE_VERSION_7 || c->hash) {
        for (size_t k = 0; k < 8; ++k)
            SAVE_U64(emlt_opened[k]);
    } else if (dst) {
        memset(dst->emlt_opened, 0, sizeof dst->emlt_opened);
    }
    return !c->failed;
}

static bool save_payload(save_cursor *c, const tod_game *src, tod_game *dst)
{
    const int64_t COORD_MAX = INT64_C(1048576);
    const int64_t FP_MAX = COORD_MAX * 65536;
    const int64_t velocity_max = INT64_C(1024) * 65536;
    const int64_t hero_extent_max = INT64_C(4096) * 65536;
    const bool extended = c->version >= SAVE_VERSION_3 || c->hash;

    if (dst && c->version < SAVE_VERSION_11)
        tod_quests_init(&dst->quests);
    if (dst && c->version < SAVE_VERSION_5)
        dst->profile_id = 0;

    SAVE_U64(tick);
    for (size_t i = 0; i < TOD_RNG_STATE_WORDS; ++i)
        SAVE_U64(rng.s[i]);
    SAVE_I32(canvas_w);
    SAVE_BOUNDS(canvas_w, 320, 4096);
    SAVE_I32(canvas_h);
    SAVE_BOUNDS(canvas_h, 240, 4096);
    SAVE_STR(level_name);
    SAVE_STR(display_name);
    SAVE_I64(cam_x);
    SAVE_BOUNDS(cam_x, -COORD_MAX, COORD_MAX);
    SAVE_I64(cam_y);
    SAVE_BOUNDS(cam_y, -COORD_MAX, COORD_MAX);
    SAVE_RANGE(active_hero, 1, TOD_GAME_PARTY-1);
    SAVE_I32(gold);
    SAVE_BOUNDS(gold, 0, 100000000);
    SAVE_I32(health_potions);
    SAVE_BOUNDS(health_potions, 0, 100000000);
    SAVE_I32(ki_potions);
    SAVE_BOUNDS(ki_potions, 0, 100000000);
    if (c->hash && (src->antidote_potions || src->restorative_potions)) {
        save_word(c, 4, UINT32_C(0x504f544e)); /* Potion inventory. */
        SAVE_I32(antidote_potions); SAVE_I32(restorative_potions);
    } else if (c->version >= SAVE_VERSION_13 && !c->hash) {
        SAVE_I32(antidote_potions); SAVE_BOUNDS(antidote_potions, 0, 100000000);
        SAVE_I32(restorative_potions); SAVE_BOUNDS(restorative_potions, 0, 100000000);
    }
    SAVE_U32(kills);
    SAVE_U32(transitions);
    SAVE_I32(selected_actor);
    for (size_t i = 0; i < TOD_GAME_PARTY; ++i) {
        SAVE_STR(party[i].id);
        SAVE_STR(party[i].display_name);
        SAVE_I64(party[i].x);
        SAVE_BOUNDS(party[i].x, -FP_MAX, FP_MAX);
        SAVE_I64(party[i].y);
        SAVE_BOUNDS(party[i].y, -FP_MAX, FP_MAX);
        SAVE_I32(party[i].target_x);
        SAVE_BOUNDS(party[i].target_x, -COORD_MAX, COORD_MAX);
        SAVE_I32(party[i].target_y);
        SAVE_BOUNDS(party[i].target_y, -COORD_MAX, COORD_MAX);
        SAVE_BOOL(party[i].has_move_target);
        SAVE_RANGE(party[i].path_len, 1, TOD_GAME_MAX_PATH);
        SAVE_RANGE(party[i].path_idx, 1, SAVE_GET(party[i].path_len));
        if (c->failed)
            return false;
        for (size_t j = 0; j < SAVE_GET(party[i].path_len); ++j) {
            SAVE_I32(party[i].path[j].x);
            SAVE_BOUNDS(party[i].path[j].x, -COORD_MAX, COORD_MAX);
            SAVE_I32(party[i].path[j].y);
            SAVE_BOUNDS(party[i].path[j].y, -COORD_MAX, COORD_MAX);
        }
        SAVE_RANGE(party[i].facing, 1, 7);
        SAVE_RANGE(party[i].anim, 4, TOD_ANIM_DEATH);
        SAVE_U16(party[i].anim_tick);
        SAVE_U16(party[i].attack_cd);
        SAVE_U16(party[i].hit_stun);
        SAVE_I32(party[i].hp);
        SAVE_I32(party[i].max_hp);
        SAVE_BOUNDS(party[i].max_hp, 1, 1000000);
        SAVE_BOUNDS(party[i].hp, 0, SAVE_GET(party[i].max_hp));
        SAVE_I32(party[i].ki);
        SAVE_I32(party[i].max_ki);
        SAVE_BOUNDS(party[i].max_ki, 0, 1000000);
        SAVE_BOUNDS(party[i].ki, 0, SAVE_GET(party[i].max_ki));
        SAVE_I32(party[i].str);
        SAVE_BOUNDS(party[i].str, 0, 1000000);
        SAVE_I32(party[i].dex);
        SAVE_BOUNDS(party[i].dex, 0, 1000000);
        SAVE_I32(party[i].vit);
        SAVE_BOUNDS(party[i].vit, 0, 1000000);
        SAVE_I32(party[i].level);
        SAVE_BOUNDS(party[i].level, 1, 9999);
        SAVE_I32(party[i].xp);
        SAVE_BOUNDS(party[i].xp, 0, 1000000000);
        SAVE_I32(party[i].next_xp);
        SAVE_BOUNDS(party[i].next_xp, 0, 1000000000);
        SAVE_I32(party[i].weapon_min);
        SAVE_BOUNDS(party[i].weapon_min, 0, 1000000);
        SAVE_I32(party[i].weapon_max);
        SAVE_BOUNDS(party[i].weapon_max, SAVE_GET(party[i].weapon_min), 1000000);
        SAVE_I32(party[i].armor_def);
        SAVE_BOUNDS(party[i].armor_def, -1000000, 1000000);
        SAVE_I32(party[i].speed_px);
        SAVE_BOUNDS(party[i].speed_px, 0, 64);
        SAVE_I32(party[i].range_px);
        SAVE_BOUNDS(party[i].range_px, 0, 2048);
        SAVE_RANGE(party[i].weapon_class, 4, TOD_WEAPON_UNARMED);
        SAVE_RANGE(party[i].armor_tier, 1, 2);
        SAVE_RANGE(party[i].weapon_slot, 1, 3);
        SAVE_BOOL(party[i].is_ranged);
        SAVE_BOOL(party[i].alive);
        SAVE_I32(party[i].target_actor);
        SAVE_U16(party[i].attack_hit_frame);
        SAVE_BOOL(party[i].attack_did_hit);
        if (c->version >= SAVE_VERSION_8) {
            for (size_t j = 0; j < 16; ++j) SAVE_U8(party[i].spell_lvl[j]);
            bool extra = false;
            if (c->hash) for (size_t j = 16; j < TOD_SPELL_COUNT; ++j) extra |= src->party[i].spell_lvl[j] != 0;
            if (extra) save_word(c, 4, UINT32_C(0x53504c58));
            if (extra || (!c->hash && c->version >= SAVE_VERSION_14))
                for (size_t j = 16; j < TOD_SPELL_COUNT; ++j) SAVE_U8(party[i].spell_lvl[j]);
            SAVE_RANGE(party[i].selected_spell, 1, c->version >= SAVE_VERSION_14 ? TOD_SPELL_COUNT : 16);
            SAVE_U8(party[i].spell_points); SAVE_U16(party[i].spell_cd);
            if (!save_status(c, src ? &src->party[i].status : NULL, dst ? &dst->party[i].status : NULL)) return false;
        } else if (dst) {
            tod_spells_init_hero(&dst->party[i]);
        }
        if (c->version >= SAVE_VERSION_12 || c->hash) {
            SAVE_RANGE(party[i].base_weapon_class, 4, TOD_WEAPON_UNARMED);
            SAVE_I32(party[i].charisma); SAVE_BOUNDS(party[i].charisma, 0, 1000000);
            SAVE_I32(party[i].str_max); SAVE_BOUNDS(party[i].str_max, 0, 1000000);
            SAVE_I32(party[i].dex_max); SAVE_BOUNDS(party[i].dex_max, 0, 1000000);
            SAVE_I32(party[i].vit_max); SAVE_BOUNDS(party[i].vit_max, 0, 1000000);
            SAVE_I32(party[i].cha_max); SAVE_BOUNDS(party[i].cha_max, 0, 1000000);
            SAVE_I32(party[i].ki_max_cap); SAVE_BOUNDS(party[i].ki_max_cap, 0, 1000000);
            SAVE_U16(party[i].stat_points); SAVE_U8(party[i].wear_atk_ctr); SAVE_U8(party[i].wear_def_ctr);
            SAVE_I32(party[i].gear_dmg_applied); SAVE_BOUNDS(party[i].gear_dmg_applied, -1000000, 1000000);
            SAVE_I32(party[i].gear_arm_applied); SAVE_BOUNDS(party[i].gear_arm_applied, -1000000, 1000000);
            SAVE_I32(party[i].base_weapon_min); SAVE_BOUNDS(party[i].base_weapon_min, 0, INT32_MAX);
            SAVE_I32(party[i].base_weapon_max); SAVE_BOUNDS(party[i].base_weapon_max, SAVE_GET(party[i].base_weapon_min), INT32_MAX);
            SAVE_I32(party[i].base_armor_def); SAVE_BOUNDS(party[i].base_armor_def, 0, INT32_MAX);
        } else if (dst) {
            tod_game_hero *h = &dst->party[i];
            h->charisma = 25; h->cha_max = 150;
            h->str_max = h->str > 150 ? h->str : 150;
            h->dex_max = h->dex > 400 ? h->dex : 400;
            h->vit_max = h->vit > 150 ? h->vit : 150;
            h->ki_max_cap = h->max_ki > 500 ? h->max_ki : 500;
        }
        if (SAVE_GET(party[i].target_actor) < -1 ||
            SAVE_GET(party[i].target_actor) >= TOD_GAME_MAX_ACTORS)
            return false;
    }
    if (c->version >= SAVE_VERSION_9) {
    for (size_t i = 0; i < TOD_GAME_RESERVES; ++i) {
        SAVE_STR(reserves[i].id);
        SAVE_STR(reserves[i].display_name);
        SAVE_I64(reserves[i].x);
        SAVE_BOUNDS(reserves[i].x, -FP_MAX, FP_MAX);
        SAVE_I64(reserves[i].y);
        SAVE_BOUNDS(reserves[i].y, -FP_MAX, FP_MAX);
        SAVE_I32(reserves[i].target_x);
        SAVE_BOUNDS(reserves[i].target_x, -COORD_MAX, COORD_MAX);
        SAVE_I32(reserves[i].target_y);
        SAVE_BOUNDS(reserves[i].target_y, -COORD_MAX, COORD_MAX);
        SAVE_BOOL(reserves[i].has_move_target);
        SAVE_RANGE(reserves[i].path_len, 1, TOD_GAME_MAX_PATH);
        SAVE_RANGE(reserves[i].path_idx, 1, SAVE_GET(reserves[i].path_len));
        if (c->failed)
            return false;
        for (size_t j = 0; j < SAVE_GET(reserves[i].path_len); ++j) {
            SAVE_I32(reserves[i].path[j].x);
            SAVE_BOUNDS(reserves[i].path[j].x, -COORD_MAX, COORD_MAX);
            SAVE_I32(reserves[i].path[j].y);
            SAVE_BOUNDS(reserves[i].path[j].y, -COORD_MAX, COORD_MAX);
        }
        SAVE_RANGE(reserves[i].facing, 1, 7);
        SAVE_RANGE(reserves[i].anim, 4, TOD_ANIM_DEATH);
        SAVE_U16(reserves[i].anim_tick);
        SAVE_U16(reserves[i].attack_cd);
        SAVE_U16(reserves[i].hit_stun);
        SAVE_I32(reserves[i].hp);
        SAVE_I32(reserves[i].max_hp);
        SAVE_BOUNDS(reserves[i].max_hp, 1, 1000000);
        SAVE_BOUNDS(reserves[i].hp, 0, SAVE_GET(reserves[i].max_hp));
        SAVE_I32(reserves[i].ki);
        SAVE_I32(reserves[i].max_ki);
        SAVE_BOUNDS(reserves[i].max_ki, 0, 1000000);
        SAVE_BOUNDS(reserves[i].ki, 0, SAVE_GET(reserves[i].max_ki));
        SAVE_I32(reserves[i].str);
        SAVE_BOUNDS(reserves[i].str, 0, 1000000);
        SAVE_I32(reserves[i].dex);
        SAVE_BOUNDS(reserves[i].dex, 0, 1000000);
        SAVE_I32(reserves[i].vit);
        SAVE_BOUNDS(reserves[i].vit, 0, 1000000);
        SAVE_I32(reserves[i].level);
        SAVE_BOUNDS(reserves[i].level, 1, 9999);
        SAVE_I32(reserves[i].xp);
        SAVE_BOUNDS(reserves[i].xp, 0, 1000000000);
        SAVE_I32(reserves[i].next_xp);
        SAVE_BOUNDS(reserves[i].next_xp, 0, 1000000000);
        SAVE_I32(reserves[i].weapon_min);
        SAVE_BOUNDS(reserves[i].weapon_min, 0, 1000000);
        SAVE_I32(reserves[i].weapon_max);
        SAVE_BOUNDS(reserves[i].weapon_max, SAVE_GET(reserves[i].weapon_min), 1000000);
        SAVE_I32(reserves[i].armor_def);
        SAVE_BOUNDS(reserves[i].armor_def, -1000000, 1000000);
        SAVE_I32(reserves[i].speed_px);
        SAVE_BOUNDS(reserves[i].speed_px, 0, 64);
        SAVE_I32(reserves[i].range_px);
        SAVE_BOUNDS(reserves[i].range_px, 0, 2048);
        SAVE_RANGE(reserves[i].weapon_class, 4, TOD_WEAPON_UNARMED);
        SAVE_RANGE(reserves[i].armor_tier, 1, 2);
        SAVE_RANGE(reserves[i].weapon_slot, 1, 3);
        SAVE_BOOL(reserves[i].is_ranged);
        SAVE_BOOL(reserves[i].alive);
        SAVE_I32(reserves[i].target_actor);
        SAVE_U16(reserves[i].attack_hit_frame);
        SAVE_BOOL(reserves[i].attack_did_hit);
        if (c->version >= SAVE_VERSION_8) {
            for (size_t j = 0; j < 16; ++j) SAVE_U8(reserves[i].spell_lvl[j]);
            bool extra = false;
            if (c->hash) for (size_t j = 16; j < TOD_SPELL_COUNT; ++j) extra |= src->reserves[i].spell_lvl[j] != 0;
            if (extra) save_word(c, 4, UINT32_C(0x53504c58));
            if (extra || (!c->hash && c->version >= SAVE_VERSION_14))
                for (size_t j = 16; j < TOD_SPELL_COUNT; ++j) SAVE_U8(reserves[i].spell_lvl[j]);
            SAVE_RANGE(reserves[i].selected_spell, 1, c->version >= SAVE_VERSION_14 ? TOD_SPELL_COUNT : 16);
            SAVE_U8(reserves[i].spell_points); SAVE_U16(reserves[i].spell_cd);
            if (!save_status(c, src ? &src->reserves[i].status : NULL, dst ? &dst->reserves[i].status : NULL)) return false;
        } else if (dst) {
            tod_spells_init_hero(&dst->reserves[i]);
        }
        if (c->version >= SAVE_VERSION_12 || c->hash) {
            SAVE_RANGE(reserves[i].base_weapon_class, 4, TOD_WEAPON_UNARMED);
            SAVE_I32(reserves[i].charisma); SAVE_BOUNDS(reserves[i].charisma, 0, 1000000);
            SAVE_I32(reserves[i].str_max); SAVE_BOUNDS(reserves[i].str_max, 0, 1000000);
            SAVE_I32(reserves[i].dex_max); SAVE_BOUNDS(reserves[i].dex_max, 0, 1000000);
            SAVE_I32(reserves[i].vit_max); SAVE_BOUNDS(reserves[i].vit_max, 0, 1000000);
            SAVE_I32(reserves[i].cha_max); SAVE_BOUNDS(reserves[i].cha_max, 0, 1000000);
            SAVE_I32(reserves[i].ki_max_cap); SAVE_BOUNDS(reserves[i].ki_max_cap, 0, 1000000);
            SAVE_U16(reserves[i].stat_points); SAVE_U8(reserves[i].wear_atk_ctr); SAVE_U8(reserves[i].wear_def_ctr);
            SAVE_I32(reserves[i].gear_dmg_applied); SAVE_BOUNDS(reserves[i].gear_dmg_applied, -1000000, 1000000);
            SAVE_I32(reserves[i].gear_arm_applied); SAVE_BOUNDS(reserves[i].gear_arm_applied, -1000000, 1000000);
            SAVE_I32(reserves[i].base_weapon_min); SAVE_BOUNDS(reserves[i].base_weapon_min, 0, INT32_MAX);
            SAVE_I32(reserves[i].base_weapon_max); SAVE_BOUNDS(reserves[i].base_weapon_max, SAVE_GET(reserves[i].base_weapon_min), INT32_MAX);
            SAVE_I32(reserves[i].base_armor_def); SAVE_BOUNDS(reserves[i].base_armor_def, 0, INT32_MAX);
        } else if (dst) {
            tod_game_hero *h = &dst->reserves[i];
            h->charisma = 25; h->cha_max = 150;
            h->str_max = h->str > 150 ? h->str : 150;
            h->dex_max = h->dex > 400 ? h->dex : 400;
            h->vit_max = h->vit > 150 ? h->vit : 150;
            h->ki_max_cap = h->max_ki > 500 ? h->max_ki : 500;
        }
        if (SAVE_GET(reserves[i].target_actor) < -1 ||
            SAVE_GET(reserves[i].target_actor) >= TOD_GAME_MAX_ACTORS)
            return false;
    }
    } else if (dst) {
        tod_services_init_reserves(dst);
    }

    if (SAVE_GET(selected_actor) < -1 ||
        SAVE_GET(selected_actor) >= TOD_GAME_MAX_ACTORS ||
        !save_actor_array(c, src ? src->actors : NULL, dst ? dst->actors : NULL,
                          src ? src->actor_count : 0, dst ? &dst->actor_count : NULL) ||
        !save_loot_array(c, src ? src->loot : NULL, dst ? dst->loot : NULL))
        return false;
    for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i) {
        if (dst && !extended)
            dst->inv[i].codex_id = UINT8_MAX;
        SAVE_BOOL(inv[i].occupied);
        if (!SAVE_GET(inv[i].occupied))
            continue;
        SAVE_RANGE(inv[i].kind, 4, extended ? (c->version >= SAVE_VERSION_13 ? TOD_LOOT_RESTORATIVE : TOD_LOOT_UBER_FRAGMENT) : TOD_LOOT_ARMOR);
        SAVE_STR(inv[i].name);
        SAVE_I32(inv[i].bonus_dmg);
        SAVE_BOUNDS(inv[i].bonus_dmg, -1000000, 1000000);
        SAVE_I32(inv[i].bonus_arm);
        SAVE_BOUNDS(inv[i].bonus_arm, -1000000, 1000000);
        SAVE_I32(inv[i].potency);
        SAVE_BOUNDS(inv[i].potency, -1000000, 1000000);
        SAVE_I32(inv[i].value);
        SAVE_BOUNDS(inv[i].value, -1000000, 1000000);
        SAVE_I8(inv[i].equipped_by);
        if (SAVE_GET(inv[i].equipped_by) < -1 ||
            SAVE_GET(inv[i].equipped_by) >= (c->version >= SAVE_VERSION_9 ? TOD_GAME_ROSTER_MAX : TOD_GAME_PARTY))
            return false;
        if (c->version >= SAVE_VERSION_9) {
            SAVE_U16(inv[i].durability);
            SAVE_U16(inv[i].max_durability);
            if (SAVE_GET(inv[i].durability) > SAVE_GET(inv[i].max_durability)) return false;
        } else if (dst) {
            dst->inv[i].durability = dst->inv[i].max_durability = 100;
        }
        if (extended) {
            SAVE_RANGE(inv[i].rarity, 1, TOD_RARITY_COMPONENT);
            SAVE_U32(inv[i].waystone_depth);
            SAVE_U8(inv[i].codex_id);
            SAVE_STR(inv[i].affix_tag);
            if ((SAVE_GET(inv[i].rarity) == TOD_RARITY_WAYSTONE) !=
                (SAVE_GET(inv[i].waystone_depth) != 0) ||
                (SAVE_GET(inv[i].codex_id) >= TOD_ENDGAME_CODEX_MAX &&
                 SAVE_GET(inv[i].codex_id) != UINT8_MAX))
                c->failed = true;
        }
        if (c->version >= SAVE_VERSION_12 || c->hash) {
            SAVE_RANGE(inv[i].equip_slot, 1, TOD_EQUIP_SLOT_COUNT - 1);
            SAVE_RANGE(inv[i].req_str, 2, INT16_MAX);
            SAVE_RANGE(inv[i].req_dex, 2, INT16_MAX);
            SAVE_RANGE(inv[i].req_level, 2, INT16_MAX);
        } else if (dst) {
            dst->inv[i].equip_slot = dst->inv[i].kind == TOD_LOOT_ARMOR ? TOD_SLOT_BODY : TOD_SLOT_WEAPON;
        }
    }
    if (dst && c->version < SAVE_VERSION_12) {
        for (size_t owner = 0; owner < TOD_GAME_ROSTER_MAX; ++owner) {
            tod_game_hero *h = owner < TOD_GAME_PARTY ? &dst->party[owner] :
                               &dst->reserves[owner - TOD_GAME_PARTY];
            int64_t dmg = 0, arm = 0;
            bool weapon_equipped = false;
            for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i) {
                const tod_game_item *it = &dst->inv[i];
                if (!it->occupied || it->equipped_by != (int8_t)owner) continue;
                if (it->equip_slot == TOD_SLOT_WEAPON) weapon_equipped = true;
                dmg += it->bonus_dmg;
                arm += it->bonus_arm;
            }
            h->base_weapon_class = !weapon_equipped ? h->weapon_class :
                strcmp(h->id, "Wizard") == 0 ? TOD_WEAPON_POLEARM :
                strcmp(h->id, "Archer") == 0 ? TOD_WEAPON_BOW : TOD_WEAPON_SWORD;
            h->base_weapon_min = (int32_t)clamp((int64_t)h->weapon_min - dmg, 0, INT32_MAX);
            h->base_weapon_max = (int32_t)clamp((int64_t)h->weapon_max - dmg, h->base_weapon_min, INT32_MAX);
            h->base_armor_def = (int32_t)clamp((int64_t)h->armor_def - arm, 0, INT32_MAX);
            tod_game_recompute_hero_gear(dst, owner);
        }
    }
    for (size_t i = 0; i < TOD_GAME_MAX_PROJ; ++i) {
        SAVE_BOOL(projs[i].active);
        if (!SAVE_GET(projs[i].active))
            continue;
        SAVE_BOOL(projs[i].from_party);
        SAVE_I64(projs[i].x);
        SAVE_BOUNDS(projs[i].x, -FP_MAX, FP_MAX);
        SAVE_I64(projs[i].y);
        SAVE_BOUNDS(projs[i].y, -FP_MAX, FP_MAX);
        SAVE_I64(projs[i].vx);
        SAVE_BOUNDS(projs[i].vx, -velocity_max, velocity_max);
        SAVE_I64(projs[i].vy);
        SAVE_BOUNDS(projs[i].vy, -velocity_max, velocity_max);
        SAVE_I32(projs[i].damage);
        SAVE_BOUNDS(projs[i].damage, 0, 1000000);
        SAVE_U16(projs[i].ttl);
        SAVE_U8(projs[i].owner_hero);
        if (c->version >= SAVE_VERSION_8) {
            SAVE_RANGE(projs[i].element, 1, TOD_ELEM_COUNT - 1);
            SAVE_RANGE(projs[i].spell_id, 1, TOD_SPELL_COUNT - 1);
            SAVE_U16(projs[i].aoe_radius); SAVE_U16(projs[i].burn_ticks);
            SAVE_U16(projs[i].freeze_ticks); SAVE_U16(projs[i].shock_ticks);
            SAVE_SIGNED(projs[i].knockback_px, 2, UINT16_MAX);
            SAVE_U8(projs[i].chains_left);
        }
        if (SAVE_GET(projs[i].from_party) &&
            SAVE_GET(projs[i].owner_hero) >= TOD_GAME_PARTY)
            return false;
    }

    for (size_t i = 0; i < TOD_SIM_SEATS; ++i) {
        SAVE_I64(coop.hero[i].x);
        SAVE_BOUNDS(coop.hero[i].x, -FP_MAX, FP_MAX);
        SAVE_I64(coop.hero[i].y);
        SAVE_BOUNDS(coop.hero[i].y, -FP_MAX, FP_MAX);
        SAVE_I64(coop.hero[i].hw);
        SAVE_BOUNDS(coop.hero[i].hw, 0, hero_extent_max);
        SAVE_I64(coop.hero[i].hh);
        SAVE_BOUNDS(coop.hero[i].hh, 0, hero_extent_max);
        SAVE_RANGE(coop.hero[i].flags, 4, TOD_COOP_GUARDED);
    }
    SAVE_I32(coop.cam_owner);
    SAVE_I64(coop.cam_x);
    SAVE_BOUNDS(coop.cam_x, -FP_MAX, FP_MAX);
    SAVE_I64(coop.cam_y);
    SAVE_BOUNDS(coop.cam_y, -FP_MAX, FP_MAX);
    SAVE_I64(coop.view.x);
    SAVE_BOUNDS(coop.view.x, -FP_MAX, FP_MAX);
    SAVE_I64(coop.view.y);
    SAVE_BOUNDS(coop.view.y, -FP_MAX, FP_MAX);
    SAVE_I64(coop.view.w);
    SAVE_BOUNDS(coop.view.w, 0, 2 * FP_MAX);
    SAVE_I64(coop.view.h);
    SAVE_BOUNDS(coop.view.h, 0, 2 * FP_MAX);
    SAVE_I64(coop.map.x);
    SAVE_BOUNDS(coop.map.x, -FP_MAX, FP_MAX);
    SAVE_I64(coop.map.y);
    SAVE_BOUNDS(coop.map.y, -FP_MAX, FP_MAX);
    SAVE_I64(coop.map.w);
    SAVE_BOUNDS(coop.map.w, 0, 2 * FP_MAX);
    SAVE_I64(coop.map.h);
    SAVE_BOUNDS(coop.map.h, 0, 2 * FP_MAX);
    SAVE_I64(coop.margin);
    SAVE_BOUNDS(coop.margin, 0, FP_MAX);
    SAVE_RANGE(coop.cam_requests, 4, (1u<<TOD_SIM_SEATS)-1);
    if (c->failed || SAVE_GET(coop.cam_owner) < -1 ||
        SAVE_GET(coop.cam_owner) >= TOD_SIM_SEATS)
        return false;

    if (c->version == SAVE_VERSION_LEGACY && !c->hash)
        return true;

    SAVE_RANGE(visited_count, 4, TOD_GAME_MAX_VISITED);
    if (c->failed)
        return false;
    if (SAVE_GET(visited_count) > 0) {
        if (src && !src->visited) {
            c->failed = true;
            return false;
        }
        if (dst) {
            dst->visited = calloc(TOD_GAME_MAX_VISITED, sizeof *dst->visited);
            if (!dst->visited) {
                c->failed = true;
                return false;
            }
        }
    }

    for (size_t v = 0; v < SAVE_GET(visited_count); ++v) {
        if (!save_level_state(c, src ? &src->visited[v] : NULL,
                              dst ? &dst->visited[v] : NULL))
            return false;
    }
    if (!extended)
        return true;

    SAVE_RANGE(coop_players, 1, TOD_GAME_PARTY);
    SAVE_BOOL(endgame_enabled);
    SAVE_BOOL(hardcore_enabled);
    SAVE_BOOL(hardcore_dead);
    SAVE_BOOL(hardcore_ledger_error);
    SAVE_BOOL(in_procedural_dungeon);
    SAVE_BOOL(uber_portal_open);
    SAVE_BOOL(loot_highlight);
    SAVE_RANGE(difficulty, 1, TOD_DIFF_HARD);
    SAVE_U64(world_seed);
    SAVE_U64(clan_id);
    SAVE_U64(vault_seq);
    if (c->version >= SAVE_VERSION_5)
        SAVE_U64(profile_id);
    if (c->version >= SAVE_VERSION_6 || c->hash)
        SAVE_U64(clan_nonce);
    SAVE_U32(dungeon_depth);
    SAVE_U32(mastery_rank);
    SAVE_U32(mastery_xp);
    SAVE_U32(terror_zone_idx);
    SAVE_U32(terror_ticks);
    SAVE_STR(return_level);
    SAVE_STR(return_point);
    for (size_t i = 0; i < TOD_RNG_STATE_WORDS; ++i)
        SAVE_U64(endgame_rng.s[i]);

    if (!save_entrances(c, src ? src->entrances : NULL, dst ? dst->entrances : NULL,
                        src ? src->entrance_count : 0, dst ? &dst->entrance_count : NULL) ||
        !save_props(c, src ? src->props : NULL, dst ? dst->props : NULL,
                    src ? src->prop_count : 0, dst ? &dst->prop_count : NULL))
        return false;
    if (c->version >= SAVE_VERSION_7 || c->hash) {
        for (size_t k = 0; k < 8; ++k)
            SAVE_U64(emlt_opened[k]);
    } else if (dst) {
        memset(dst->emlt_opened, 0, sizeof dst->emlt_opened);
    }
    if (c->version >= SAVE_VERSION_10) {
        SAVE_RANGE(ai.stance, 1, TOD_STANCE_COUNT - 1);
        SAVE_RANGE(ai.formation, 1, TOD_FORM_COUNT - 1);
    } else if (dst) {
        dst->ai.stance = TOD_STANCE_NEUTRAL;
        dst->ai.formation = TOD_FORM_WEDGE;
    }
    if (c->version >= SAVE_VERSION_11 || c->hash) {
        for (size_t i = 0; i < TOD_QUEST_COUNT; ++i) {
            SAVE_RANGE(quests.status[i], 1, TOD_QSTAT_DONE); /* width=1 byte, range 0..TOD_QSTAT_DONE */
            SAVE_U32(quests.progress[i]);
            SAVE_U16(quests.obj_mask[i]);
        }
        SAVE_BOOL(quests.campaign_victory);
        SAVE_BOOL(quests.ng_plus_unlocked);
        SAVE_U32(quests.ng_plus_cycle);
    }
    if (c->hash) {
        if (src->clan_name[0] != '\0') {
            save_word(c, 4, UINT32_C(0x434c414e));
            SAVE_STR(clan_name);
        }
    } else if (c->version >= SAVE_VERSION_15) {
        SAVE_STR(clan_name);
    }
    return !c->failed;
}

#undef SAVE_BOUNDS
#undef SAVE_WORD
#undef SAVE_SIGNED
#undef SAVE_RANGE
#undef SAVE_GET
#undef SAVE_U8
#undef SAVE_U16
#undef SAVE_U32
#undef SAVE_U64
#undef SAVE_I8
#undef SAVE_I32
#undef SAVE_I64
#undef SAVE_BOOL
#undef SAVE_STR

uint64_t tod_game_digest(const tod_game *g)
{
    if (!g)
        return 0;

    tod_hasher h;
    tod_hasher_init(&h);
    tod_hasher_bytes(&h, "TODGAME1", 8);
    save_cursor c = {.hash = &h, .left = TOD_GAME_SAVE_MAX_BYTES, .version = SAVE_VERSION_CURRENT};
    (void)save_payload(&c, g, NULL);
    return tod_hasher_digest(&h);
}

int tod_game_save_encode(const tod_game *g, uint8_t **out_buf, size_t *out_len)
{
    if (!g || !out_buf || !out_len)
        return -1;

    uint8_t *buf = malloc(TOD_GAME_SAVE_MAX_BYTES);
    if (!buf)
        return -1;

    save_cursor payload = {.out = buf + SAVE_HEADER_SIZE,
                           .left = TOD_GAME_SAVE_MAX_BYTES - SAVE_HEADER_SIZE,
                           .version = SAVE_VERSION_CURRENT};
    if (!save_payload(&payload, g, NULL)) {
        free(buf);
        return -1;
    }

    size_t len = TOD_GAME_SAVE_MAX_BYTES - payload.left;
    size_t payload_len = len - SAVE_HEADER_SIZE;
    memcpy(buf, "TODSAV01", 8);
    save_cursor header = {.out = buf + 8, .left = 8};
    save_word(&header, 4, SAVE_VERSION_CURRENT);
    save_word(&header, 4, payload_len);
    tod_sha256_bytes(buf + SAVE_HEADER_SIZE, payload_len, buf + 16);
    *out_buf = buf;
    *out_len = len;
    return 0;
}

static void save_free_geometry(tod_game *g)
{
    tod_world_lex_free(&g->lex);
    tod_world_stripped_free(&g->stripped);
    tod_world_walk_free(&g->walk);
}

static void save_free_staged(tod_game *s)
{
    if (!s)
        return;
    save_free_geometry(s);
    free(s->visited);
    free(s);
}

static int save_reload_level(tod_game *g, const char *name, tod_game **out_reloaded)
{
    if (out_reloaded)
        *out_reloaded = NULL;
    tod_game *staged = malloc(sizeof *staged);
    if (!staged)
        return -1;
    /* Preserve party, co-op and endgame state while borrowing VFS/INI. */
    *staged = *g;
    /* Own visited/geometry separately from g before tod_game_change_level. */
    staged->visited = NULL;
    staged->visited_count = 0;
    staged->lex = (tod_world_lex){0};
    staged->stripped = (tod_world_stripped){0};
    staged->walk = (tod_world_walk){0};
    staged->level_loaded = false;
    staged->has_walk = false;
    staged->gate_count = 0;

    int result = tod_game_change_level(staged, name, NULL);
    if (result == 0 && out_reloaded) {
        *out_reloaded = staged;
        return 0;
    }
    save_free_staged(staged);
    return result;
}

static tod_game *save_read(const uint8_t *buf, size_t len, uint32_t *out_version)
{
    if (out_version)
        *out_version = 0;
    if (!buf || len < SAVE_HEADER_SIZE || len > TOD_GAME_SAVE_MAX_BYTES ||
        memcmp(buf, "TODSAV01", 8) != 0)
        return NULL;

    save_cursor header = {.in = buf + 8, .left = 8};
    uint64_t version = save_word(&header, 4, 0);
    uint64_t payload_len = save_word(&header, 4, 0);
    if (version < SAVE_VERSION_LEGACY || version > SAVE_VERSION_CURRENT ||
        payload_len != len - SAVE_HEADER_SIZE)
        return NULL;

    uint8_t sha[32];
    tod_sha256_bytes(buf + SAVE_HEADER_SIZE, len - SAVE_HEADER_SIZE, sha);
    if (!tod_sha256_eq(buf + 16, sha))
        return NULL;

    tod_game *tmp = calloc(1, sizeof *tmp);
    if (!tmp)
        return NULL;
    save_cursor payload = {.in = buf + SAVE_HEADER_SIZE, .left = (size_t)payload_len,
                           .version = (uint32_t)version};
    if (!save_payload(&payload, NULL, tmp) || payload.left != 0) {
        free(tmp->visited);
        free(tmp);
        return NULL;
    }
    if (out_version)
        *out_version = (uint32_t)version;
    return tmp;
}

int tod_game_save_peek_summary(const uint8_t *buf, size_t len, char *level_out, size_t level_cap,
                               int *hero_level_out, uint64_t *gold_out)
{
    tod_game *tmp = save_read(buf, len, NULL);
    if (!tmp) return -1;
    if (level_out && level_cap) snprintf(level_out, level_cap, "%s", tmp->level_name);
    if (hero_level_out) *hero_level_out = tmp->active_hero < TOD_GAME_PARTY ? tmp->party[tmp->active_hero].level : 1;
    if (gold_out) *gold_out = tmp->gold;
    free(tmp->visited);
    free(tmp);
    return 0;
}

int tod_game_save_peek_identity(const uint8_t *buf, size_t len, bool *out_endgame,
                                uint64_t *out_profile_id, uint64_t *out_clan_id,
                                uint64_t *out_clan_nonce)
{
    tod_game *tmp = save_read(buf, len, NULL);
    if (!tmp)
        return -1;

    if (out_endgame)
        *out_endgame = tmp->endgame_enabled;
    if (out_profile_id)
        *out_profile_id = tmp->profile_id;
    if (out_clan_id)
        *out_clan_id = tmp->clan_id;
    if (out_clan_nonce)
        *out_clan_nonce = tmp->clan_nonce;
    free(tmp->visited);
    free(tmp);
    return 0;
}

int tod_game_save_decode(tod_game *g, const uint8_t *buf, size_t len)
{
    if (!g || (g->hardcore_enabled && (g->hardcore_dead || !g->profile)))
        return -1;

    uint32_t version = 0;
    tod_game *tmp = save_read(buf, len, &version);
    if (!tmp)
        return -1;

    tod_game *reloaded = NULL;

    if ((tmp->coop_players > 1 && tmp->active_hero != 0) ||
        (tmp->endgame_enabled && !g->profile && tmp->profile_id != 0) ||
        (tmp->endgame_enabled && g->profile &&
         !tod_endgame_profile_can_load(g->profile, tmp->profile_id, tmp->clan_id,
                                      tmp->clan_nonce, tmp->vault_seq)) ||
        tmp->endgame_enabled != g->endgame_enabled ||
        (g->endgame_enabled &&
         (tmp->clan_id == 0 || (tmp->hardcore_enabled && tmp->hardcore_dead) ||
          tmp->difficulty != g->difficulty ||
          tmp->hardcore_enabled != g->hardcore_enabled ||
          (g->profile && tod_endgame_profile_is_fallen(g->profile, tmp->clan_id)))) ||
        (g->has_vfs && g->has_ini && tmp->level_name[0] &&
         strncmp(g->level_name, tmp->level_name, sizeof g->level_name) != 0 &&
         save_reload_level(g, tmp->level_name, &reloaded) != 0)) {
        free(tmp->visited);
        free(tmp);
        return -1;
    }

    bool prof_changed = false;
    if (tmp->endgame_enabled && g->profile &&
        tod_endgame_profile_reconcile_load(g->profile, tmp->profile_id, tmp->clan_id,
                                          tmp->clan_nonce, tmp->vault_seq, &prof_changed) != 0) {
        save_free_staged(reloaded);
        free(tmp->visited);
        free(tmp);
        return -1;
    }

    if (reloaded) {
        save_free_geometry(g);
        g->lex = reloaded->lex;
        g->stripped = reloaded->stripped;
        g->walk = reloaded->walk;
        g->level_loaded = reloaded->level_loaded;
        g->has_walk = reloaded->has_walk;
        memcpy(g->gates, reloaded->gates, sizeof g->gates);
        g->gate_count = reloaded->gate_count;
        reloaded->lex = (tod_world_lex){0};
        reloaded->stripped = (tod_world_stripped){0};
        reloaded->walk = (tod_world_walk){0};
        save_free_staged(reloaded);
    }

    tod_spells_init_defaults(&g->spells);
    if (g->has_vfs && g->vfs)
        tod_spells_load_vfs(&g->spells, g->vfs);
    g->ai.stance = tmp->ai.stance;
    g->ai.formation = tmp->ai.formation;
    g->quests = tmp->quests;
    g->tick = tmp->tick;
    g->rng = tmp->rng;
    g->canvas_w = tmp->canvas_w;
    g->canvas_h = tmp->canvas_h;
    memcpy(g->level_name, tmp->level_name, sizeof g->level_name);
    memcpy(g->display_name, tmp->display_name, sizeof g->display_name);
    memcpy(g->clan_name, tmp->clan_name, sizeof g->clan_name);
    g->cam_x = tmp->cam_x;
    g->cam_y = tmp->cam_y;
    g->active_hero = tmp->active_hero;
    g->gold = tmp->gold;
    g->health_potions = tmp->health_potions;
    g->ki_potions = tmp->ki_potions;
    g->antidote_potions = tmp->antidote_potions;
    g->restorative_potions = tmp->restorative_potions;
    g->kills = tmp->kills;
    g->transitions = tmp->transitions;
    g->selected_actor = tmp->selected_actor;
    memcpy(g->party, tmp->party, sizeof g->party);
    if (version < SAVE_VERSION_9 && g->has_vfs)
        tod_services_init_reserves(g);
    else
        memcpy(g->reserves, tmp->reserves, sizeof g->reserves);
    memcpy(g->actors, tmp->actors, sizeof g->actors);
    g->actor_count = tmp->actor_count;
    memcpy(g->loot, tmp->loot, sizeof g->loot);
    memcpy(g->inv, tmp->inv, sizeof g->inv);
    memcpy(g->projs, tmp->projs, sizeof g->projs);
    g->coop = tmp->coop;
    tod_coop_view_for_canvas(&g->coop.view, g->canvas_w, g->canvas_h);
    g->coop_players = tmp->coop_players;
    g->endgame_enabled = tmp->endgame_enabled;
    g->hardcore_enabled = tmp->hardcore_enabled;
    g->hardcore_dead = tmp->hardcore_dead;
    g->hardcore_ledger_error = tmp->hardcore_ledger_error;
    g->in_procedural_dungeon = tmp->in_procedural_dungeon;
    g->uber_portal_open = tmp->uber_portal_open;
    g->loot_highlight = tmp->loot_highlight;
    g->difficulty = tmp->difficulty;
    g->world_seed = tmp->world_seed;
    g->clan_id = tmp->clan_id;
    g->clan_nonce = tmp->clan_nonce;
    g->vault_seq = tmp->vault_seq;
    g->profile_id = tmp->profile_id;
    g->profile_needs_commit = prof_changed;
    g->dungeon_depth = tmp->dungeon_depth;
    g->mastery_rank = tmp->mastery_rank;
    g->mastery_xp = tmp->mastery_xp;
    g->terror_zone_idx = tmp->terror_zone_idx;
    g->terror_ticks = tmp->terror_ticks;
    memcpy(g->return_level, tmp->return_level, sizeof g->return_level);
    memcpy(g->return_point, tmp->return_point, sizeof g->return_point);
    g->endgame_rng = tmp->endgame_rng;
    memcpy(g->entrances, tmp->entrances, sizeof g->entrances);
    g->entrance_count = tmp->entrance_count;
    memcpy(g->props, tmp->props, sizeof g->props);
    g->prop_count = tmp->prop_count;
    memcpy(g->emlt_opened, tmp->emlt_opened, sizeof g->emlt_opened);
    memset(g->popups, 0, sizeof g->popups);
    tod_game_clear_audio_events(g);
    tod_game_push_msg(g, "Loaded saved game");
    free(g->visited);
    g->visited = tmp->visited;
    g->visited_count = tmp->visited_count;
    tmp->visited = NULL;
    free(tmp);
    return 0;
}
