#include "sim/game.h"
#include <limits.h>
#include <string.h>

void tod_game_init_reserve_character(tod_game *, tod_game_hero *, const char *);

static bool gear(const tod_game_item *it)
{
    return it->occupied && it->kind >= TOD_LOOT_SWORD && it->kind <= TOD_LOOT_ARMOR;
}
static int32_t bounded(int64_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : (int32_t)v;
}
static tod_game_hero *hero_at(tod_game *g, unsigned n)
{
    return n < TOD_GAME_PARTY ? &g->party[n] : &g->reserves[n - TOD_GAME_PARTY];
}
static void clear_negative(tod_game_hero *h)
{
    h->status.burn_ticks = h->status.freeze_ticks = 0;
    h->status.shock_ticks = h->status.terror_ticks = 0;
    h->status.burn_dmg = 0;
    h->status.poison_ticks = 0; h->status.poison_dmg = 0;
}
static void clear_swap_state(tod_game_hero *h)
{
    h->target_actor = -1;
    h->anim = h->alive ? TOD_ANIM_NEUTRAL : TOD_ANIM_DEATH;
    h->anim_tick = 0; h->attack_did_hit = false; h->hit_stun = 0;
    h->has_move_target = false; h->path_len = 0; h->path_idx = 0;
}
void tod_services_init_reserves(tod_game *g)
{
    static const char *const names[] = {"Berserker", "Brick", "Ninja"};
    if (!g) return;
    for (size_t i = 0; i < TOD_GAME_RESERVES; ++i)
        tod_game_init_reserve_character(g, &g->reserves[i], names[i]);
}
int32_t tod_services_repair_cost(const tod_game *g)
{
    int64_t total = 0;
    if (!g) return 0;
    for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i)
        if (gear(&g->inv[i]) && g->inv[i].durability < g->inv[i].max_durability)
            total += g->inv[i].max_durability - g->inv[i].durability;
    return bounded(total, 0, INT32_MAX);
}
int32_t tod_services_forge_cost(const tod_game *g)
{
    if (!g) return 0;
    return bounded(100 + (int64_t)g->party[g->active_hero < TOD_GAME_PARTY ? g->active_hero : 0].level * 50, 0, INT32_MAX);
}
int32_t tod_services_revive_cost(const tod_game_hero *h)
{
    return h ? bounded((int64_t)h->level * 50, 0, INT32_MAX) : 0;
}
bool tod_services_can_access(const tod_game *g, uint8_t op)
{
    (void)op;
    if (!g || g->in_procedural_dungeon) return false;
    const uint64_t radius = UINT64_C(320) * 65536;
    for (size_t i = 0; i < g->actor_count && i < TOD_GAME_MAX_ACTORS; ++i) {
        const tod_game_actor *actor = &g->actors[i];
        if (!actor->active || !actor->alive || !actor->hostile) continue;
        for (size_t j = 0; j < TOD_GAME_PARTY; ++j) {
            const tod_game_hero *hero = &g->party[j];
            if (!hero->alive) continue;
            uint64_t dx = actor->x >= hero->x ? (uint64_t)actor->x - (uint64_t)hero->x : (uint64_t)hero->x - (uint64_t)actor->x;
            uint64_t dy = actor->y >= hero->y ? (uint64_t)actor->y - (uint64_t)hero->y : (uint64_t)hero->y - (uint64_t)actor->y;
            if (dx <= radius && dy <= radius && dx * dx + dy * dy <= radius * radius)
                return false;
        }
    }
    return true;
}
bool tod_services_exec(tod_game *g, uint8_t op, uint8_t a, uint8_t b)
{
    if (!g) return false;
    if (!tod_services_can_access(g, op)) {
        tod_game_push_msg(g, "Shrine services unavailable in combat or dungeons");
        return false;
    }
    if (op == TOD_SVC_SWAP_RESERVE) {
        if (a >= TOD_GAME_PARTY || b >= TOD_GAME_RESERVES) return false;
        int64_t x = g->party[a].x, y = g->party[a].y;
        tod_game_hero temp = g->party[a]; g->party[a] = g->reserves[b]; g->reserves[b] = temp;
        g->party[a].x = x; g->party[a].y = y;
        clear_swap_state(&g->party[a]); clear_swap_state(&g->reserves[b]);
        for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i) {
            if (g->inv[i].equipped_by == (int8_t)a) g->inv[i].equipped_by = (int8_t)(4 + b);
            else if (g->inv[i].equipped_by == (int8_t)(4 + b)) g->inv[i].equipped_by = (int8_t)a;
        }
        g->coop.hero[a].x = x; g->coop.hero[a].y = y;
        if (g->active_hero == a) g->selected_actor = -1;
        return true;
    }
    if (op == TOD_SVC_REVIVE_HERO) {
        if (a >= TOD_GAME_ROSTER_MAX || g->hardcore_enabled) return false;
        tod_game_hero *h = hero_at(g, a); int32_t cost = tod_services_revive_cost(h);
        if (h->alive || g->gold < cost) return false;
        g->gold -= cost; h->alive = true; h->hp = h->max_hp; h->ki = h->max_ki;
        h->anim = TOD_ANIM_NEUTRAL; clear_negative(h); return true;
    }
    if (op == TOD_SVC_SMITH_REPAIR_ALL) {
        int32_t cost = tod_services_repair_cost(g); if (g->gold < cost) return false;
        g->gold -= cost;
        for (size_t i = 0; i < TOD_GAME_INV_MAX; ++i)
            if (gear(&g->inv[i])) g->inv[i].durability = g->inv[i].max_durability;
        for (size_t i = 0; i < TOD_GAME_ROSTER_MAX; ++i) tod_game_recompute_hero_gear(g, i);
        return true;
    }
    if (op >= TOD_SVC_SMITH_FORGE_SWORD && op <= TOD_SVC_SMITH_FORGE_ARMOR) {
        size_t i = 0; while (i < TOD_GAME_INV_MAX && g->inv[i].occupied) ++i;
        int32_t cost = tod_services_forge_cost(g);
        if (i == TOD_GAME_INV_MAX || g->gold < cost) return false;
        int32_t level = bounded(g->party[g->active_hero < 4 ? g->active_hero : 0].level, 1, 9999);
        tod_loot_kind kind = (tod_loot_kind)(TOD_LOOT_SWORD + op - TOD_SVC_SMITH_FORGE_SWORD);
        tod_game_item item = {.occupied = true, .kind = kind, .equipped_by = -1,
            .equip_slot = kind == TOD_LOOT_ARMOR ? TOD_SLOT_BODY : TOD_SLOT_WEAPON,
            .durability = 100, .max_durability = 100, .codex_id = UINT8_MAX,
            .value = cost, .bonus_dmg = kind == TOD_LOOT_ARMOR ? 0 : level * 2 + 4,
            .bonus_arm = kind == TOD_LOOT_ARMOR ? level * 2 + 4 : 0};
        const char *name = kind == TOD_LOOT_SWORD ? "Forged Sword" : kind == TOD_LOOT_BOW ? "Forged Bow" : "Forged Armor";
        memcpy(item.name, name, strlen(name) + 1); g->inv[i] = item; g->gold -= cost; return true;
    }
    if (op == TOD_SVC_SMITH_CUSTOMIZE) {
        if (a >= TOD_GAME_INV_MAX || b >= TOD_GAME_INV_MAX || a == b || !gear(&g->inv[a]) ||
            !g->inv[b].occupied || g->inv[b].kind != TOD_LOOT_COMPONENT || g->gold < 60) return false;
        tod_game_item *it = &g->inv[a]; int32_t *bonus = it->kind == TOD_LOOT_ARMOR ? &it->bonus_arm : &it->bonus_dmg;
        int32_t old = *bonus; *bonus = bounded((int64_t)old + 4 + g->inv[b].potency / 2, -1000000, 1000000);
        memcpy(it->affix_tag, "Forged", 7); it->durability = it->max_durability;
        for (size_t i = 0; i < TOD_GAME_ROSTER_MAX; ++i) tod_game_recompute_hero_gear(g, i);
        g->inv[b] = (tod_game_item){.equipped_by = -1, .codex_id = UINT8_MAX}; g->gold -= 60; return true;
    }
    if (op == TOD_SVC_SMITH_SOCKET) {
        if (a >= TOD_GAME_INV_MAX || b >= TOD_GAME_INV_MAX || a == b || !gear(&g->inv[a]) ||
            !g->inv[b].occupied || g->inv[b].kind != TOD_LOOT_COMPONENT || g->gold < 75) return false;
        tod_game_item *it = &g->inv[a];
        int32_t *bonus = it->kind == TOD_LOOT_ARMOR ? &it->bonus_arm : &it->bonus_dmg;
        *bonus = bounded((int64_t)*bonus + 5, INT32_MIN, INT32_MAX);
        it->value = bounded((int64_t)it->value + 40, INT32_MIN, INT32_MAX);
        if (!it->affix_tag[0]) memcpy(it->affix_tag, "Socketed", 9);
        if (it->equipped_by >= 0 && it->equipped_by < TOD_GAME_ROSTER_MAX)
            tod_game_recompute_hero_gear(g, (size_t)it->equipped_by);
        g->inv[b] = (tod_game_item){.equipped_by = -1, .codex_id = UINT8_MAX};
        g->gold -= 75;
        if (g->audio_event_count < TOD_GAME_AUDIO_MAX)
            g->audio_events[g->audio_event_count++] = (tod_game_audio_ev){.kind = TOD_AUD_EV_EQUIP};
        tod_game_push_msg(g, "Blacksmith socketed gear");
        return true;
    }
    if (op == TOD_SVC_SMITH_SELL) {
        if (a >= TOD_GAME_INV_MAX || !g->inv[a].occupied || g->inv[a].equipped_by >= 0) return false;
        int32_t value = g->inv[a].value / 2; if (value < 10) value = 10;
        g->gold = bounded((int64_t)g->gold + value, 0, 100000000);
        g->inv[a] = (tod_game_item){.equipped_by = -1, .codex_id = UINT8_MAX}; return true;
    }
    if (op == TOD_SVC_PRIEST_HEAL_PARTY) {
        if (g->gold < 25 && g->level_loaded && !strstr(g->level_name, "Shrine") &&
            !strstr(g->level_name, "Citadel")) return false;
        if (g->gold >= 25) g->gold -= 25;
        for (size_t i = 0; i < TOD_GAME_PARTY; ++i) if (g->party[i].alive) {
            tod_game_hero *h = &g->party[i]; h->hp = h->max_hp; h->ki = h->max_ki; clear_negative(h);
        }
        return true;
    }
    if (op == TOD_SVC_PRIEST_BUY_HP || op == TOD_SVC_PRIEST_BUY_KI) {
        int32_t *count = op == TOD_SVC_PRIEST_BUY_HP ? &g->health_potions : &g->ki_potions;
        int32_t cost = op == TOD_SVC_PRIEST_BUY_HP ? 30 : 35;
        if (*count >= 99 || g->gold < cost) return false;
        ++*count; g->gold -= cost; return true;
    }
    if (op == TOD_SVC_PRIEST_BUY_ANTIDOTE || op == TOD_SVC_PRIEST_BUY_RESTORATIVE) {
        int32_t *count = op == TOD_SVC_PRIEST_BUY_ANTIDOTE ? &g->antidote_potions : &g->restorative_potions;
        int32_t cost = op == TOD_SVC_PRIEST_BUY_ANTIDOTE ? 35 : 120;
        if (*count >= 99 || g->gold < cost) return false;
        ++*count; g->gold -= cost; return true;
    }
    if (op == TOD_SVC_PRIEST_OFFERING) {
        if (g->gold < 100) return false;
        g->gold -= 100;
        for (size_t i = 0; i < TOD_GAME_PARTY; ++i) if (g->party[i].alive) {
            tod_game_hero *h = &g->party[i];
            if (h->status.shield_ticks < 900) h->status.shield_ticks = 900;
            if (h->status.shield_power < 8) h->status.shield_power = 8;
            if (h->status.haste_ticks < 450) h->status.haste_ticks = 450;
            h->status.poison_ticks = 0; h->status.poison_dmg = 0;
        }
        tod_game_push_msg(g, "Shrine Blessing bestowed on clan!");
        if (g->audio_event_count < TOD_GAME_AUDIO_MAX) {
            tod_game_audio_ev *ev = &g->audio_events[g->audio_event_count++];
            *ev = (tod_game_audio_ev){.kind = TOD_AUD_EV_PORTAL};
        }
        return true;
    }
    return false;
}
