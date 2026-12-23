/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/endgame.h"

#include <errno.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/sha256.h"

enum {
    PROFILE_HEADER = 48,
    PROFILE_VERSION_LEGACY = 1,
    PROFILE_VERSION_2 = 2,
    PROFILE_VERSION_3 = 3,
    PROFILE_VERSION_4 = 4,
    PROFILE_VERSION = 5,
    PROFILE_FIXED_LEGACY = 1 + 4 * 8 + 4 + 4 + TOD_ENDGAME_STASH_MAX + 4,
    PROFILE_FIXED_V2 = PROFILE_FIXED_LEGACY + 4 + 1,
    PROFILE_FIXED_V4 = PROFILE_FIXED_V2 + 8,
    PROFILE_FIXED = PROFILE_FIXED_V4 + 1,
    PROFILE_ITEM = 1 + 1 + 4 * 4 + 4 + 1 + 48 + 32,
    PROFILE_TX = 3 + 3 * 8 + PROFILE_ITEM,
    PROFILE_CLAN_TX = 8 + 8 + 4 + TOD_ENDGAME_SAVE_PATH_CAP,
    PROFILE_MIN_LEGACY = PROFILE_HEADER + PROFILE_FIXED_LEGACY,
    PROFILE_MIN_V2 = PROFILE_HEADER + PROFILE_FIXED_V2,
    PROFILE_MIN_V4 = PROFILE_HEADER + PROFILE_FIXED_V4,
    PROFILE_MIN = PROFILE_HEADER + PROFILE_FIXED,
    PROFILE_MAX = TOD_ENDGAME_PROFILE_MAX_BYTES,
    PROFILE_CLAN_SEQ_V2_V3 = 16,
    PROFILE_CLAN_SEQ = 24,
    PROFILE_CLAN_SEQ_BYTES_V4 = PROFILE_MAX - PROFILE_MIN_V4
                            - TOD_ENDGAME_STASH_MAX * PROFILE_ITEM
                            - TOD_ENDGAME_FALLEN_MAX * 8 - PROFILE_TX,
    PROFILE_MAX_CLAN_SEQS_V2_V3 = PROFILE_CLAN_SEQ_BYTES_V4 / PROFILE_CLAN_SEQ_V2_V3,
    PROFILE_MAX_CLAN_SEQS_V4 = PROFILE_CLAN_SEQ_BYTES_V4 / PROFILE_CLAN_SEQ,
    PROFILE_MAX_CLAN_SEQS = (PROFILE_CLAN_SEQ_BYTES_V4 - (PROFILE_FIXED - PROFILE_FIXED_V4)
                            - PROFILE_CLAN_TX) / PROFILE_CLAN_SEQ,
    PROFILE_PATH_CAP = 512
};

static const char profile_magic[] = "TODEGP01";

static void put_le(uint8_t **out, uint64_t word, size_t width)
{
    for (size_t i = 0; i < width; ++i) {
        *(*out)++ = (uint8_t)word;
        word >>= 8;
    }
}

static uint64_t get_le(const uint8_t **in, size_t width)
{
    uint64_t word = 0;
    for (size_t i = 0; i < width; ++i)
        word |= (uint64_t)*(*in)++ << (8 * i);
    return word;
}

static int32_t get_i32(const uint8_t **in)
{
    uint32_t word = (uint32_t)get_le(in, 4);
    if (word <= INT32_MAX)
        return (int32_t)word;
    return -1 - (int32_t)(UINT32_MAX - word);
}

static void put_text(uint8_t **out, const char *text, size_t width)
{
    memset(*out, 0, width);
    memcpy(*out, text, strlen(text));
    *out += width;
}

static bool get_text(const uint8_t **in, char *text, size_t width)
{
    const uint8_t *p = *in;
    const uint8_t *nul = memchr(p, 0, width);
    if (!nul)
        return false;
    for (const uint8_t *tail = nul + 1; tail < p + width; ++tail)
        if (*tail != 0)
            return false;
    memcpy(text, p, width);
    *in += width;
    return true;
}

static bool valid_item(const tod_endgame_item_record *item)
{
    /* Kind and numeric stats retain their caller-defined representations. */
    return (unsigned)item->rarity <= TOD_RARITY_COMPONENT
        && (item->codex_id < TOD_ENDGAME_CODEX_MAX || item->codex_id == UINT8_MAX)
        && ((item->rarity == TOD_RARITY_WAYSTONE) == (item->waystone_depth != 0))
        && memchr(item->name, 0, sizeof item->name)
        && memchr(item->affix_tag, 0, sizeof item->affix_tag);
}

static void put_item(uint8_t **out, const tod_endgame_item_record *item)
{
    *(*out)++ = item->kind;
    *(*out)++ = (uint8_t)item->rarity;
    put_le(out, (uint32_t)item->bonus_dmg, 4);
    put_le(out, (uint32_t)item->bonus_arm, 4);
    put_le(out, (uint32_t)item->potency, 4);
    put_le(out, (uint32_t)item->value, 4);
    put_le(out, item->waystone_depth, 4);
    *(*out)++ = item->codex_id;
    put_text(out, item->name, sizeof item->name);
    put_text(out, item->affix_tag, sizeof item->affix_tag);
}

static bool get_item(const uint8_t **in, tod_endgame_item_record *item)
{
    item->kind = *(*in)++;
    item->rarity = (tod_item_rarity)*(*in)++;
    item->bonus_dmg = get_i32(in);
    item->bonus_arm = get_i32(in);
    item->potency = get_i32(in);
    item->value = get_i32(in);
    item->waystone_depth = (uint32_t)get_le(in, 4);
    item->codex_id = *(*in)++;
    return get_text(in, item->name, sizeof item->name)
        && get_text(in, item->affix_tag, sizeof item->affix_tag)
        && valid_item(item);
}

static uint32_t clan_seq_index(const tod_endgame_profile *prof, uint64_t clan_id)
{
    if (prof && clan_id && prof->clan_seqs
        && prof->clan_seq_count <= PROFILE_MAX_CLAN_SEQS_V2_V3) {
        for (uint32_t i = 0; i < prof->clan_seq_count; ++i)
            if (prof->clan_seqs[i].clan_id == clan_id)
                return i;
    }
    return UINT32_MAX;
}

static bool valid_clan_seq_storage(const tod_endgame_profile *prof)
{
    return prof->clan_seq_count <= prof->clan_seq_cap
        && prof->clan_seq_cap <= PROFILE_MAX_CLAN_SEQS_V2_V3
        && (prof->clan_seq_cap == 0 || prof->clan_seqs);
}

static int ensure_clan_seq_space(tod_endgame_profile *prof)
{
    if (!valid_clan_seq_storage(prof) || prof->clan_seq_count >= PROFILE_MAX_CLAN_SEQS)
        return -1;
    if (prof->clan_seq_count == prof->clan_seq_cap) {
        uint32_t cap = prof->clan_seq_cap ? prof->clan_seq_cap * 2 : 16;
        if (cap > PROFILE_MAX_CLAN_SEQS)
            cap = PROFILE_MAX_CLAN_SEQS;
        tod_endgame_clan_seq *new_arr = realloc(prof->clan_seqs, (size_t)cap * sizeof *new_arr);
        if (!new_arr)
            return -1;
        prof->clan_seqs = new_arr;
        prof->clan_seq_cap = cap;
    }
    return 0;
}

static void remove_clan_seq_at(tod_endgame_profile *prof, uint32_t index)
{
    uint32_t last = --prof->clan_seq_count;
    prof->clan_seqs[index] = prof->clan_seqs[last];
    prof->clan_seqs[last] = (tod_endgame_clan_seq){0};
}

static bool valid_profile(const tod_endgame_profile *prof, uint32_t max_clan_seqs)
{
    if (!prof->profile_id || (!prof->generation && !prof->revision) || !prof->next_clan_id
        || (prof->codex_discovered >> TOD_ENDGAME_CODEX_MAX)
        || prof->fallen_count > TOD_ENDGAME_FALLEN_MAX
        || prof->clan_seq_count > max_clan_seqs
        || (prof->clan_seq_count != 0 && !prof->clan_seqs)
        || (prof->hardcore && (uint64_t)prof->living_hardcore_clans
                              + prof->fallen_count > TOD_ENDGAME_FALLEN_MAX))
        return false;
    for (uint32_t i = 0; i < prof->fallen_count; ++i) {
        if (!prof->fallen_clans[i])
            return false;
        for (uint32_t j = 0; j < i; ++j)
            if (prof->fallen_clans[i] == prof->fallen_clans[j])
                return false;
    }
    for (uint32_t i = 0; i < prof->clan_seq_count; ++i) {
        const tod_endgame_clan_seq *seq = &prof->clan_seqs[i];
        if (!seq->clan_id || !seq->clan_nonce || seq->vault_seq > prof->stash_seq)
            return false;
        for (uint32_t j = 0; j < i; ++j)
            if (prof->clan_seqs[j].clan_id == seq->clan_id)
                return false;
    }
    const tod_endgame_vault_tx *tx = &prof->pending_tx;
    if (tx->active && (tx->is_deposit > 1 || tx->stash_slot >= TOD_ENDGAME_STASH_MAX
        || tx->inv_slot >= TOD_ENDGAME_INV_MAX || !tx->clan_id
        || tx->to_seq <= tx->from_seq || tx->to_seq > prof->stash_seq
        || tod_endgame_profile_clan_vault_seq(prof, tx->clan_id) != tx->to_seq
        || !tx->item.occupied || !valid_item(&tx->item)
        || prof->stash[tx->stash_slot].occupied != (tx->is_deposit != 0)))
        return false;
    const tod_endgame_clan_tx *clan = &prof->pending_clan;
    if (clan->active && (!clan->clan_id || !clan->clan_nonce
        || (clan->prev_codex >> TOD_ENDGAME_CODEX_MAX)
        || !clan->save_path[0] || !memchr(clan->save_path, '\0', sizeof clan->save_path)
        || tod_endgame_profile_clan_nonce(prof, clan->clan_id) != clan->clan_nonce
        || tod_endgame_profile_is_fallen(prof, clan->clan_id)))
        return false;
    return true;
}

void tod_endgame_profile_init(tod_endgame_profile *prof, bool hardcore)
{
    if (prof)
        *prof = (tod_endgame_profile){.hardcore = hardcore, .profile_id = 1,
                                      .generation = 1, .next_clan_id = 1};
}

void tod_endgame_profile_shutdown(tod_endgame_profile *prof)
{
    if (prof) {
        free(prof->clan_seqs);
        *prof = (tod_endgame_profile){0};
    }
}

int tod_endgame_profile_clone(tod_endgame_profile *dst, const tod_endgame_profile *src)
{
    if (!dst || !src || src->clan_seq_count > PROFILE_MAX_CLAN_SEQS_V2_V3
        || (src->clan_seq_count != 0 && !src->clan_seqs))
        return -1;

    tod_endgame_clan_seq *new_arr = NULL;
    if (src->clan_seq_count != 0) {
        size_t bytes = (size_t)src->clan_seq_count * sizeof *new_arr;
        new_arr = malloc(bytes);
        if (!new_arr)
            return -1;
        memcpy(new_arr, src->clan_seqs, bytes);
    }

    tod_endgame_profile copy = *src;
    copy.clan_seqs = new_arr;
    copy.clan_seq_cap = new_arr ? src->clan_seq_count : 0;
    free(dst->clan_seqs);
    *dst = copy;
    return 0;
}

/* The payload stores a partition byte, profile ID, counters and Codex bits, then each
 * stash slot's presence byte and optional item, followed by the Fallen Ledger,
 * clan sequences and the vault and clan transactions' presence bytes and optional data.
 * Text fields have fixed widths and zero padding through the end of the field. */
int tod_endgame_profile_encode(const tod_endgame_profile *prof, uint8_t **out_buf,
                               size_t *out_len)
{
    if (!prof || !out_buf || !out_len || !valid_profile(prof, PROFILE_MAX_CLAN_SEQS))
        return -1;
    const tod_endgame_vault_tx *tx = &prof->pending_tx;
    const tod_endgame_clan_tx *clan = &prof->pending_clan;
    size_t len = PROFILE_MIN + (size_t)prof->fallen_count * 8
                 + (size_t)prof->clan_seq_count * PROFILE_CLAN_SEQ;
    if (tx->active)
        len += PROFILE_TX;
    if (clan->active)
        len += PROFILE_CLAN_TX;
    for (size_t i = 0; i < TOD_ENDGAME_STASH_MAX; ++i) {
        if (prof->stash[i].occupied) {
            if (!valid_item(&prof->stash[i]))
                return -1;
            len += PROFILE_ITEM;
        }
    }

    if (len > TOD_ENDGAME_PROFILE_MAX_BYTES)
        return -1;
    uint8_t *buf = malloc(len);
    if (!buf)
        return -1;
    memcpy(buf, profile_magic, sizeof profile_magic - 1);
    uint8_t *p = buf + sizeof profile_magic - 1;
    put_le(&p, PROFILE_VERSION, 4);
    put_le(&p, len - PROFILE_HEADER, 4);

    p = buf + PROFILE_HEADER;
    *p++ = prof->hardcore;
    put_le(&p, prof->profile_id, 8);
    put_le(&p, prof->generation, 8);
    put_le(&p, prof->revision, 8);
    put_le(&p, prof->next_clan_id, 8);
    put_le(&p, prof->stash_seq, 8);
    put_le(&p, prof->codex_discovered, 4);
    put_le(&p, prof->living_hardcore_clans, 4);
    for (size_t i = 0; i < TOD_ENDGAME_STASH_MAX; ++i) {
        const tod_endgame_item_record *item = &prof->stash[i];
        *p++ = item->occupied;
        if (item->occupied)
            put_item(&p, item);
    }
    put_le(&p, prof->fallen_count, 4);
    for (uint32_t i = 0; i < prof->fallen_count; ++i)
        put_le(&p, prof->fallen_clans[i], 8);
    put_le(&p, prof->clan_seq_count, 4);
    for (uint32_t i = 0; i < prof->clan_seq_count; ++i) {
        put_le(&p, prof->clan_seqs[i].clan_id, 8);
        put_le(&p, prof->clan_seqs[i].clan_nonce, 8);
        put_le(&p, prof->clan_seqs[i].vault_seq, 8);
    }
    *p++ = tx->active;
    if (tx->active) {
        *p++ = tx->is_deposit;
        *p++ = tx->stash_slot;
        *p++ = tx->inv_slot;
        put_le(&p, tx->clan_id, 8);
        put_le(&p, tx->from_seq, 8);
        put_le(&p, tx->to_seq, 8);
        put_item(&p, &tx->item);
    }
    *p++ = clan->active;
    if (clan->active) {
        put_le(&p, clan->clan_id, 8);
        put_le(&p, clan->clan_nonce, 8);
        put_le(&p, clan->prev_codex, 4);
        put_text(&p, clan->save_path, sizeof clan->save_path);
    }
    tod_sha256_bytes(buf + PROFILE_HEADER, len - PROFILE_HEADER, buf + 16);
    *out_buf = buf;
    *out_len = len;
    return 0;
}

int tod_endgame_profile_decode(tod_endgame_profile *prof, bool expected_hardcore,
                               const uint8_t *buf, size_t len)
{
    tod_endgame_profile decoded = {.hardcore = expected_hardcore};
    if (!prof || !buf || len < PROFILE_MIN_LEGACY || len > PROFILE_MAX
        || memcmp(buf, profile_magic, sizeof profile_magic - 1) != 0)
        goto fail;
    const uint8_t *p = buf + sizeof profile_magic - 1;
    uint64_t version = get_le(&p, 4);
    if (version < PROFILE_VERSION_LEGACY || version > PROFILE_VERSION
        || (version == PROFILE_VERSION && len < PROFILE_MIN)
        || (version >= PROFILE_VERSION_3 && len < PROFILE_MIN_V4)
        || (version == PROFILE_VERSION_2 && len < PROFILE_MIN_V2)
        || get_le(&p, 4) != len - PROFILE_HEADER)
        goto fail;

    uint8_t digest[32];
    tod_sha256_bytes(buf + PROFILE_HEADER, len - PROFILE_HEADER, digest);
    if (!tod_sha256_eq(digest, buf + 16))
        goto fail;

    p = buf + PROFILE_HEADER;
    const uint8_t *end = buf + len;
    if (*p++ != (uint8_t)expected_hardcore)
        goto fail;
    decoded.profile_id = version >= PROFILE_VERSION_3 ? get_le(&p, 8) : 1;
    decoded.generation = get_le(&p, 8);
    decoded.revision = get_le(&p, 8);
    decoded.next_clan_id = get_le(&p, 8);
    decoded.stash_seq = get_le(&p, 8);
    decoded.codex_discovered = (uint32_t)get_le(&p, 4);
    decoded.living_hardcore_clans = (uint32_t)get_le(&p, 4);
    for (size_t i = 0; i < TOD_ENDGAME_STASH_MAX; ++i) {
        if (p == end || *p > 1)
            goto fail;
        tod_endgame_item_record *item = &decoded.stash[i];
        item->occupied = *p++ != 0;
        if (item->occupied && (end - p < PROFILE_ITEM || !get_item(&p, item)))
            goto fail;
    }
    if (end - p < 4)
        goto fail;
    decoded.fallen_count = (uint32_t)get_le(&p, 4);
    if (decoded.fallen_count > TOD_ENDGAME_FALLEN_MAX
        || (size_t)(end - p) < (size_t)decoded.fallen_count * 8)
        goto fail;
    for (uint32_t i = 0; i < decoded.fallen_count; ++i)
        decoded.fallen_clans[i] = get_le(&p, 8);
    uint32_t max_clan_seqs = PROFILE_MAX_CLAN_SEQS_V2_V3;
    if (version >= PROFILE_VERSION_4)
        max_clan_seqs = version == PROFILE_VERSION_4
            ? PROFILE_MAX_CLAN_SEQS_V4 : PROFILE_MAX_CLAN_SEQS;
    if (version != PROFILE_VERSION_LEGACY) {
        size_t clan_seq_width = version >= PROFILE_VERSION_4
            ? PROFILE_CLAN_SEQ : PROFILE_CLAN_SEQ_V2_V3;
        if (end - p < 4)
            goto fail;
        decoded.clan_seq_count = (uint32_t)get_le(&p, 4);
        if (decoded.clan_seq_count > max_clan_seqs
            || (size_t)(end - p) < (size_t)decoded.clan_seq_count * clan_seq_width + 1)
            goto fail;
        if (decoded.clan_seq_count != 0) {
            decoded.clan_seqs = calloc(decoded.clan_seq_count, sizeof *decoded.clan_seqs);
            if (!decoded.clan_seqs)
                goto fail;
            decoded.clan_seq_cap = decoded.clan_seq_count;
        }
        for (uint32_t i = 0; i < decoded.clan_seq_count; ++i) {
            decoded.clan_seqs[i].clan_id = get_le(&p, 8);
            decoded.clan_seqs[i].clan_nonce = version >= PROFILE_VERSION_4 ? get_le(&p, 8) : 1;
            decoded.clan_seqs[i].vault_seq = get_le(&p, 8);
        }
        tod_endgame_vault_tx *tx = &decoded.pending_tx;
        if (*p > 1)
            goto fail;
        tx->active = *p++ != 0;
        if (tx->active) {
            if (end - p < PROFILE_TX)
                goto fail;
            tx->is_deposit = *p++;
            tx->stash_slot = *p++;
            tx->inv_slot = *p++;
            tx->clan_id = get_le(&p, 8);
            tx->from_seq = get_le(&p, 8);
            tx->to_seq = get_le(&p, 8);
            tx->item.occupied = true;
            if (!get_item(&p, &tx->item))
                goto fail;
        }
    }
    if (version == PROFILE_VERSION) {
        tod_endgame_clan_tx *clan = &decoded.pending_clan;
        if (p == end || *p > 1)
            goto fail;
        clan->active = *p++ != 0;
        if (clan->active) {
            if (end - p != PROFILE_CLAN_TX)
                goto fail;
            clan->clan_id = get_le(&p, 8);
            clan->clan_nonce = get_le(&p, 8);
            clan->prev_codex = (uint32_t)get_le(&p, 4);
            if (!get_text(&p, clan->save_path, sizeof clan->save_path))
                goto fail;
        }
    }
    if (p != end || !valid_profile(&decoded, max_clan_seqs))
        goto fail;
    tod_endgame_profile_shutdown(prof);
    *prof = decoded;
    return 0;

fail:
    tod_endgame_profile_shutdown(&decoded);
    return -1;
}

static bool profile_path(char out[PROFILE_PATH_CAP], const char *dir,
                         bool hardcore, const char *extension)
{
    if (!dir || !*dir)
        return false;
    size_t n = strlen(dir);
    int written = snprintf(out, PROFILE_PATH_CAP, "%s%sendgame_%s.%s", dir,
                           dir[n - 1] == '/' ? "" : "/",
                           hardcore ? "hardcore" : "softcore", extension);
    return written >= 0 && written < PROFILE_PATH_CAP;
}

static int load_profile(const char *path, bool hardcore, tod_endgame_profile *out)
{
    FILE *fp;
    uint64_t size;
    errno = 0;
    tod_platform_open_status status = tod_platform_open_regular_ro(path, &fp, &size);
    if (status != TOD_PLATFORM_OPEN_OK) {
#ifdef ENOENT
        if (status == TOD_PLATFORM_OPEN_IO && errno == ENOENT) {
            tod_endgame_profile_init(out, hardcore);
            tod_hasher seed = {.h = tod_now_ns() ^ (uint64_t)(uintptr_t)out
                                   ^ (uint64_t)hardcore};
            tod_hasher_bytes(&seed, path, strlen(path));
            tod_rng rng;
            tod_rng_seed(&rng, tod_hasher_digest(&seed));
            do {
                out->profile_id = tod_rng_next_u64(&rng);
            } while (out->profile_id == 0);
            return 0;
        }
#endif
        return -1;
    }

    uint8_t *buf = NULL;
    if (size >= PROFILE_MIN_LEGACY && size <= PROFILE_MAX)
        buf = malloc((size_t)size);
    bool read_ok = buf && fread(buf, 1, (size_t)size, fp) == (size_t)size
                       && fgetc(fp) == EOF && !ferror(fp);
    int closed = fclose(fp);
    int result = -1;
    if (read_ok && closed == 0)
        result = tod_endgame_profile_decode(out, hardcore, buf, (size_t)size);
    free(buf);
    return result;
}

int tod_endgame_profile_open_and_load(const char *dir, bool hardcore,
                                      tod_endgame_profile *out,
                                      tod_platform_lock **out_lock)
{
    char lock_path[PROFILE_PATH_CAP], data_path[PROFILE_PATH_CAP];
    if (!out)
        return -1;
    *out = (tod_endgame_profile){0};
    if (!out_lock || !profile_path(lock_path, dir, hardcore, "lock")
        || !profile_path(data_path, dir, hardcore, "todprof")
        || tod_platform_ensure_dir(dir) != 0)
        return -1;
    tod_platform_lock *lock = tod_platform_lock_acquire(lock_path);
    if (!lock)
        return -1;
    if (load_profile(data_path, hardcore, out) != 0) {
        tod_platform_lock_release(lock);
        return -1;
    }
    *out_lock = lock;
    return 0;
}

int tod_endgame_profile_commit(const char *dir, bool hardcore,
                               tod_endgame_profile *prof)
{
    char path[PROFILE_PATH_CAP];
    if (!prof || prof->hardcore != hardcore
        || (prof->generation == UINT64_MAX && prof->revision == UINT64_MAX)
        || !profile_path(path, dir, hardcore, "todprof"))
        return -1;

    uint64_t generation = prof->generation, revision = prof->revision;
    if (revision == UINT64_MAX) {
        ++prof->generation;
        prof->revision = 1;
    } else {
        ++prof->revision;
    }

    uint8_t *buf;
    size_t len;
    int result = tod_endgame_profile_encode(prof, &buf, &len);
    if (result == 0) {
        result = tod_platform_write_atomic(path, buf, len);
        free(buf);
    }
    if (result != 0) {
        prof->generation = generation;
        prof->revision = revision;
    }
    return result;
}

static bool hardcore_clans_full(const tod_endgame_profile *prof)
{
    return prof->hardcore && (uint64_t)prof->living_hardcore_clans + prof->fallen_count
        >= TOD_ENDGAME_FALLEN_MAX;
}

int tod_endgame_profile_reserve_living_clan(tod_endgame_profile *prof)
{
    if (!prof || hardcore_clans_full(prof))
        return -1;
    if (prof->hardcore)
        ++prof->living_hardcore_clans;
    return 0;
}

int tod_endgame_profile_alloc_clan_id(tod_endgame_profile *prof, uint64_t *out_id)
{
    if (!prof || !out_id || prof->next_clan_id == 0
        || prof->next_clan_id == UINT64_MAX || hardcore_clans_full(prof)
        || ensure_clan_seq_space(prof) != 0)
        return -1;

    uint64_t id = prof->next_clan_id;
    static _Atomic uint64_t nonce_counter;
    uint64_t counter = atomic_fetch_add_explicit(&nonce_counter, 1, memory_order_relaxed) + 1;
    tod_hasher seed;
    tod_hasher_init(&seed);
    tod_hasher_u64(&seed, tod_now_ns());
    tod_hasher_u64(&seed, prof->profile_id);
    tod_hasher_u64(&seed, id);
    tod_hasher_u64(&seed, (uint64_t)(uintptr_t)prof);
    tod_hasher_u64(&seed, prof->revision);
    tod_hasher_u64(&seed, counter);
    tod_rng rng;
    tod_rng_seed(&rng, tod_hasher_digest(&seed));
    uint64_t nonce;
    do {
        nonce = tod_rng_next_u64(&rng);
    } while (nonce == 0);

    prof->clan_seqs[prof->clan_seq_count++] = (tod_endgame_clan_seq){
        .clan_id = id, .clan_nonce = nonce
    };
    if (prof->hardcore)
        ++prof->living_hardcore_clans;
    ++prof->next_clan_id;
    *out_id = id;
    return 0;
}

uint64_t tod_endgame_profile_clan_nonce(const tod_endgame_profile *prof, uint64_t clan_id)
{
    uint32_t index = clan_seq_index(prof, clan_id);
    return index == UINT32_MAX ? 0 : prof->clan_seqs[index].clan_nonce;
}

void tod_endgame_profile_release_clan_id(tod_endgame_profile *prof, uint64_t clan_id)
{
    if (!prof)
        return;
    if (prof->hardcore && prof->living_hardcore_clans > 0)
        --prof->living_hardcore_clans;
    if (clan_id && (!prof->pending_tx.active || prof->pending_tx.clan_id != clan_id)) {
        uint32_t index = clan_seq_index(prof, clan_id);
        if (index != UINT32_MAX)
            remove_clan_seq_at(prof, index);
    }
}

int tod_endgame_profile_restore_clan(tod_endgame_profile *prof, uint64_t clan_id,
                                     uint64_t clan_nonce)
{
    if (!prof || !clan_id || !clan_nonce || tod_endgame_profile_is_fallen(prof, clan_id)
        || hardcore_clans_full(prof))
        return -1;

    uint32_t index = clan_seq_index(prof, clan_id);
    if (index == UINT32_MAX) {
        if (ensure_clan_seq_space(prof) != 0)
            return -1;
        prof->clan_seqs[prof->clan_seq_count++] = (tod_endgame_clan_seq){
            .clan_id = clan_id, .clan_nonce = clan_nonce
        };
    } else if (prof->clan_seqs[index].clan_nonce != clan_nonce) {
        return -1;
    }
    if (prof->hardcore)
        ++prof->living_hardcore_clans;
    return 0;
}

bool tod_endgame_profile_is_fallen(const tod_endgame_profile *prof,
                                  uint64_t clan_id)
{
    if (!prof || !clan_id || prof->fallen_count > TOD_ENDGAME_FALLEN_MAX)
        return false;
    for (uint32_t i = 0; i < prof->fallen_count; ++i)
        if (prof->fallen_clans[i] == clan_id)
            return true;
    return false;
}

int tod_endgame_profile_record_fallen(tod_endgame_profile *prof, uint64_t clan_id)
{
    if (!prof || !clan_id)
        return -1;
    if (tod_endgame_profile_is_fallen(prof, clan_id))
        return 0;
    if (prof->fallen_count >= TOD_ENDGAME_FALLEN_MAX)
        return -1;
    prof->fallen_clans[prof->fallen_count++] = clan_id;
    if (!prof->pending_tx.active || prof->pending_tx.clan_id != clan_id) {
        uint32_t index = clan_seq_index(prof, clan_id);
        if (index != UINT32_MAX)
            remove_clan_seq_at(prof, index);
    }
    if (prof->hardcore && prof->living_hardcore_clans > 0)
        --prof->living_hardcore_clans;
    return 0;
}

uint64_t tod_endgame_profile_clan_vault_seq(const tod_endgame_profile *prof, uint64_t clan_id)
{
    uint32_t index = clan_seq_index(prof, clan_id);
    return index == UINT32_MAX ? 0 : prof->clan_seqs[index].vault_seq;
}

int tod_endgame_profile_begin_vault_tx(tod_endgame_profile *prof, uint64_t clan_id,
                                       bool is_deposit, uint8_t stash_slot, uint8_t inv_slot,
                                       const tod_endgame_item_record *item,
                                       uint64_t *out_new_seq)
{
    if (!prof || prof->pending_clan.active || !clan_id || prof->stash_seq == UINT64_MAX
        || stash_slot >= TOD_ENDGAME_STASH_MAX || inv_slot >= TOD_ENDGAME_INV_MAX
        || !valid_clan_seq_storage(prof))
        return -1;

    uint64_t pending_clan_id = prof->pending_tx.active ? prof->pending_tx.clan_id : 0;
    for (uint32_t i = prof->clan_seq_count; i > 0; --i) {
        uint64_t entry_id = prof->clan_seqs[i - 1].clan_id;
        if (entry_id != pending_clan_id && tod_endgame_profile_is_fallen(prof, entry_id))
            remove_clan_seq_at(prof, i - 1);
    }
    if (prof->pending_tx.active)
        return -1;

    tod_endgame_item_record *stash = &prof->stash[stash_slot];
    if (is_deposit ? stash->occupied || !item || !item->occupied || !valid_item(item)
                   : !stash->occupied)
        return -1;

    uint32_t index = clan_seq_index(prof, clan_id);
    if (index == UINT32_MAX && ensure_clan_seq_space(prof) != 0)
        return -1;

    tod_endgame_item_record item_copy = is_deposit ? *item : *stash;
    item_copy.occupied = true;
    if (index == UINT32_MAX) {
        index = prof->clan_seq_count++;
        prof->clan_seqs[index] = (tod_endgame_clan_seq){.clan_id = clan_id, .clan_nonce = 1};
    }
    tod_endgame_clan_seq *seq = &prof->clan_seqs[index];
    uint64_t from_seq = seq->vault_seq;
    uint64_t to_seq = ++prof->stash_seq;
    seq->vault_seq = to_seq;
    *stash = is_deposit ? item_copy : (tod_endgame_item_record){.codex_id = UINT8_MAX};
    prof->pending_tx = (tod_endgame_vault_tx){
        .active = true, .is_deposit = is_deposit, .stash_slot = stash_slot,
        .inv_slot = inv_slot, .clan_id = clan_id, .from_seq = from_seq,
        .to_seq = to_seq, .item = item_copy
    };
    if (out_new_seq)
        *out_new_seq = to_seq;
    return 0;
}

int tod_endgame_profile_abort_vault_tx(tod_endgame_profile *prof)
{
    if (!prof || !prof->pending_tx.active)
        return -1;
    const tod_endgame_vault_tx *tx = &prof->pending_tx;
    uint32_t index = clan_seq_index(prof, tx->clan_id);
    if (index == UINT32_MAX || tx->stash_slot >= TOD_ENDGAME_STASH_MAX)
        return -1;

    prof->stash[tx->stash_slot] = tx->is_deposit
        ? (tod_endgame_item_record){.codex_id = UINT8_MAX} : tx->item;
    prof->clan_seqs[index].vault_seq = tx->from_seq;
    tod_endgame_profile_finish_vault_tx(prof);
    return 0;
}

void tod_endgame_profile_finish_vault_tx(tod_endgame_profile *prof)
{
    if (prof)
        prof->pending_tx = (tod_endgame_vault_tx){0};
}

bool tod_endgame_profile_can_load(const tod_endgame_profile *prof, uint64_t save_profile_id,
                                  uint64_t clan_id, uint64_t save_clan_nonce,
                                  uint64_t save_vault_seq)
{
    if (!prof || !clan_id || !save_clan_nonce || !save_profile_id
        || save_profile_id != prof->profile_id
        || clan_id >= prof->next_clan_id
        || (prof->hardcore && prof->living_hardcore_clans == 0)
        || tod_endgame_profile_is_fallen(prof, clan_id))
        return false;
    uint32_t index = clan_seq_index(prof, clan_id);
    if (index == UINT32_MAX || prof->clan_seqs[index].clan_nonce != save_clan_nonce)
        return false;
    const tod_endgame_vault_tx *tx = &prof->pending_tx;
    if (tx->active && tx->clan_id == clan_id)
        return save_vault_seq == tx->to_seq || save_vault_seq == tx->from_seq;
    return save_vault_seq == prof->clan_seqs[index].vault_seq;
}

int tod_endgame_profile_reconcile_load(tod_endgame_profile *prof, uint64_t save_profile_id,
                                       uint64_t clan_id, uint64_t save_clan_nonce,
                                       uint64_t save_vault_seq, bool *out_profile_changed)
{
    if (out_profile_changed)
        *out_profile_changed = false;
    if (!tod_endgame_profile_can_load(prof, save_profile_id, clan_id, save_clan_nonce,
                                      save_vault_seq))
        return -1;
    const tod_endgame_vault_tx *tx = &prof->pending_tx;
    if (tx->active && tx->clan_id == clan_id) {
        if (save_vault_seq == tx->to_seq)
            tod_endgame_profile_finish_vault_tx(prof);
        else if (tod_endgame_profile_abort_vault_tx(prof) != 0)
            return -1;
        if (out_profile_changed)
            *out_profile_changed = true;
    }
    if (prof->pending_clan.active && prof->pending_clan.clan_id == clan_id
        && prof->pending_clan.clan_nonce == save_clan_nonce) {
        prof->pending_clan = (tod_endgame_clan_tx){0};
        if (out_profile_changed)
            *out_profile_changed = true;
    }
    return 0;
}

const char *tod_rarity_name(tod_item_rarity r)
{
    static const char *const names[] = {
        "Normal", "Magic", "Rare", "Unique", "Waystone", "Uber Frag", "Component"
    };
    return (unsigned)r <= TOD_RARITY_COMPONENT ? names[r] : "Unknown";
}

int32_t tod_endgame_scale_stat(int32_t base, uint32_t depth, tod_difficulty diff,
                               bool is_hp)
{
    static const uint32_t difficulty_pct[] = {100, 115, 145, 185};
    if (base <= 0)
        return 1;

    const uint64_t step_pct = is_hp ? 25 : 12;
    const uint64_t tier = depth > 100 ? 100 : depth;
    const uint64_t depth_pct = 100 + tier * step_pct;
    const uint64_t diff_pct = (unsigned)diff <= TOD_DIFF_HARD
                              ? difficulty_pct[diff] : 100;
    const uint64_t scaled = (uint64_t)base * depth_pct * diff_pct / 10000;
    return scaled > 1000000 ? 1000000 : (int32_t)scaled;
}

uint32_t tod_endgame_roll_affixes(tod_rng *rng, uint32_t depth, bool force_boss,
                                 char *out_tag, size_t tag_cap)
{
    static const char *const names[] = {
        "Fast", "Strong", "Iron", "Fire", "Frost", "Cursed", "Vampiric"
    };
    uint32_t available = TOD_AFFIX_BOSS_GUARDIAN - 1u;
    uint32_t mask = force_boss ? TOD_AFFIX_BOSS_GUARDIAN : 0;
    unsigned count = 1u + (unsigned)((rng ? tod_rng_next_u64(rng) : depth) % 3u);
    char tag[64] = "[";
    if (force_boss)
        strcat(tag, "Guardian");

    for (unsigned i = 0; i < count; ++i) {
        uint64_t roll = rng ? tod_rng_next_u64(rng) : (uint64_t)depth + i;
        unsigned index = (unsigned)(roll % (7u - i));
        unsigned affix = 0;
        for (;; ++affix) {
            if ((available & (UINT32_C(1) << affix)) && index-- == 0)
                break;
        }

        uint32_t bit = UINT32_C(1) << affix;
        if (mask)
            strcat(tag, " | ");
        strcat(tag, names[affix]);
        mask |= bit;
        available &= ~bit;
    }
    strcat(tag, "]");
    if (out_tag && tag_cap)
        snprintf(out_tag, tag_cap, "%s", tag);
    return mask;
}

static char endgame_ascii_lower(char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (char)(ch + ('a' - 'A')) : ch;
}

static bool endgame_starts_with(const char *text, const char *prefix)
{
    while (*prefix) {
        if (!*text || endgame_ascii_lower(*text++) != endgame_ascii_lower(*prefix++))
            return false;
    }
    return true;
}

static bool endgame_contains(const char *text, const char *part)
{
    for (; *text; ++text)
        if (endgame_starts_with(text, part))
            return true;
    return false;
}

static bool endgame_floor_matches(const char *name, bool uber, bool cave)
{
    if (!name || !*name)
        return false;
    if (uber)
        return endgame_contains(name, "Lair") || endgame_contains(name, "DrkCitadel")
            || endgame_contains(name, "DarkWarlord")
            || endgame_contains(name, "Cave_DrkWarlord");
    if (cave)
        return endgame_starts_with(name, "Cave");
    return endgame_contains(name, "DrkCitadel") || endgame_contains(name, "Dark")
        || endgame_contains(name, "Citadel") || endgame_contains(name, "Wilderness")
        || endgame_contains(name, "Mountain");
}

void tod_endgame_pick_floor_level(const tod_world_ini *ini, tod_rng *rng,
                                  tod_entrance_kind kind, uint32_t depth,
                                  char out_level[64])
{
    if (!out_level)
        return;

    const bool uber = kind == TOD_ENTRANCE_UBER;
    const bool cave = kind == TOD_ENTRANCE_CAVE || (depth & 1u);
    const char *picked = NULL;
    const char *shrine = NULL;
    size_t matches = 0;

    if (ini && ini->levels) {
        for (size_t i = 0; i < ini->level_count; ++i) {
            const char *name = ini->levels[i].level_name;
            if (!endgame_floor_matches(name, uber, cave))
                continue;
            if (endgame_contains(name, "Citadel1_Shrine")) {
                shrine = name;
                continue;
            }
            ++matches;
            if (matches == 1 || (rng && tod_rng_next_u64(rng) % matches == 0))
                picked = name;
        }
    }

    if (!picked)
        picked = shrine;
    if (!picked) {
        if (uber)
            picked = "Abyssal_Lair";
        else if (cave)
            picked = "Endless_Cavern";
        else if (kind == TOD_ENTRANCE_HOUSE || kind == TOD_ENTRANCE_SHRINE)
            picked = "Endless_Sanctum";
        else
            picked = "Endless_Citadel";
    }
    snprintf(out_level, 64, "%s", picked);
}

void tod_endgame_terror_zone_name(const tod_world_ini *ini, uint32_t zone_idx,
                                  char *out_name, size_t cap)
{
    static const char *const fallback[] = {
        "Mori Citadel Exterior", "Muddy Caverns", "Wilderness Crossing",
        "Mountain Ridge", "Dark Warlord Outer"
    };
    if (!out_name || !cap)
        return;

    size_t count = 0;
    if (ini && ini->levels)
        for (size_t i = 0; i < ini->level_count; ++i)
            if (ini->levels[i].level_name && ini->levels[i].level_name[0])
                ++count;

    if (count) {
        size_t remaining = zone_idx % count;
        for (size_t i = 0; i < ini->level_count; ++i) {
            const tod_world_level_info *level = &ini->levels[i];
            if (!level->level_name || !level->level_name[0])
                continue;
            if (remaining == 0) {
                snprintf(out_name, cap, "%s",
                         level->display_name[0] ? level->display_name : level->level_name);
                return;
            }
            --remaining;
        }
    }
    snprintf(out_name, cap, "%s", fallback[zone_idx % (sizeof fallback / sizeof fallback[0])]);
}

static const tod_endgame_codex_def endgame_codex[] = {
    { 0, 3, TOD_RARITY_UNIQUE,    22,  0, "Masamune Soulblade",      "Soulbound"},
    { 1, 3, TOD_RARITY_UNIQUE,    24,  0, "Muramasa Bloodedge",      "Vampiric"},
    { 2, 3, TOD_RARITY_UNIQUE,    23,  1, "Kusanagi Stormbrand",     "Storm"},
    { 3, 3, TOD_RARITY_UNIQUE,    20,  3, "Honjo Masamune",          "Balanced"},
    { 4, 3, TOD_RARITY_UNIQUE,    25,  0, "Dojikiri Yasutsuna",      "Oni Slayer"},
    { 5, 3, TOD_RARITY_UNIQUE,    21,  2, "Onimaru Demonfang",       "Cursed"},
    { 6, 3, TOD_RARITY_UNIQUE,    19,  4, "Mikazuki Munechika",      "Moonlit"},
    { 7, 3, TOD_RARITY_UNIQUE,    18,  5, "Juzumaru Tsunetsugu",     "Blessed"},
    { 8, 4, TOD_RARITY_UNIQUE,    20,  0, "Hachiman Greatbow",       "Strong"},
    { 9, 4, TOD_RARITY_UNIQUE,    17,  2, "Yoichi Crescent Bow",     "Precise"},
    {10, 4, TOD_RARITY_UNIQUE,    21,  0, "Raiden Thunderbow",       "Thunder"},
    {11, 4, TOD_RARITY_UNIQUE,    19,  1, "Amaterasu Sunbow",        "Sunfire"},
    {12, 5, TOD_RARITY_UNIQUE,     0, 22, "Kurogane O-Yoroi",        "Iron"},
    {13, 5, TOD_RARITY_UNIQUE,     0, 24, "Takeda Shogun Plate",     "Guardian"},
    {14, 5, TOD_RARITY_UNIQUE,     3, 20, "Oda Demonsteel Mail",     "Demonsteel"},
    {15, 5, TOD_RARITY_UNIQUE,     1, 21, "Uesugi Frostguard",       "Frost"},
    {16, 5, TOD_RARITY_UNIQUE,     0, 18, "Dragonscale Kabuto",      "Dragonscale"},
    {17, 5, TOD_RARITY_UNIQUE,     2, 19, "Eclipse Shadowweave",     "Shadow"},
    {18, 6, TOD_RARITY_COMPONENT,  4,  0, "Jade Soul Shard",         "Soul"},
    {19, 6, TOD_RARITY_COMPONENT,  5,  0, "Crimson Oni Horn",        "Oni"},
    {20, 6, TOD_RARITY_COMPONENT,  3,  1, "Tempest Thunderstone",    "Tempest"},
    {21, 6, TOD_RARITY_COMPONENT,  4,  1, "Sunfire Amber",           "Fire"},
    {22, 6, TOD_RARITY_COMPONENT,  0,  4, "Lotus Moonstone",         "Lotus"},
    {23, 6, TOD_RARITY_COMPONENT,  2,  3, "Void Obsidian Core",       "Void"}
};

_Static_assert(sizeof endgame_codex / sizeof endgame_codex[0] == TOD_ENDGAME_CODEX_MAX,
               "Codex table size must match the profile limit");

size_t tod_endgame_codex_count(void)
{
    return sizeof endgame_codex / sizeof endgame_codex[0];
}

const tod_endgame_codex_def *tod_endgame_codex_get(uint8_t id)
{
    return id < tod_endgame_codex_count() ? &endgame_codex[id] : NULL;
}

bool tod_endgame_codex_record(tod_endgame_profile *prof, uint8_t id)
{
    if (!prof || id >= TOD_ENDGAME_CODEX_MAX)
        return false;
    const uint32_t bit = UINT32_C(1) << id;
    if (prof->codex_discovered & bit)
        return false;
    prof->codex_discovered |= bit;
    return true;
}

static int32_t endgame_add_bonus(int32_t base, int32_t bonus)
{
    return base > INT32_MAX - bonus ? INT32_MAX : base + bonus;
}

int tod_endgame_cube_transmute(tod_endgame_item_record *items, size_t count,
                               tod_cube_recipe recipe, tod_rng *rng,
                               uint32_t depth, bool *out_uber_ready,
                               char *out_msg, size_t msg_cap)
{
    static const struct {
        tod_item_rarity ingredient;
        const char *missing;
    } recipes[] = {
        {TOD_RARITY_COMPONENT, "Three components are required."},
        {TOD_RARITY_COMPONENT, "A gear item and a component are required."},
        {TOD_RARITY_WAYSTONE, "Three waystones are required."},
        {TOD_RARITY_UBER_FRAGMENT, "Three Uber fragments are required."}
    };
    const char *msg = "Unknown cube recipe.";
    int result = -1;
    (void)depth;
    if (out_uber_ready)
        *out_uber_ready = false;

    if ((unsigned)recipe > TOD_CUBE_OPEN_UBER)
        goto done;
    msg = recipes[recipe].missing;
    if (!items)
        goto done;

    tod_endgame_item_record *ingredients[3];
    tod_endgame_item_record *gear = NULL;
    const bool reforge = recipe == TOD_CUBE_REFORGE_GEAR;
    const size_t needed = reforge ? 1 : 3;
    size_t found = 0;

    for (size_t i = 0; i < count; ++i) {
        tod_endgame_item_record *item = &items[i];
        if (!item->occupied)
            continue;
        if (found < needed && item->rarity == recipes[recipe].ingredient)
            ingredients[found++] = item;
        if (reforge && !gear && (unsigned)item->rarity <= TOD_RARITY_UNIQUE
            && item->kind >= 3 && item->kind <= 5)
            gear = item;
        if (found == needed && (!reforge || gear))
            break;
    }
    if (found < needed || (reforge && !gear))
        goto done;

    tod_endgame_item_record *first = ingredients[0];
    size_t consume_from = 1;
    switch (recipe) {
    case TOD_CUBE_UPGRADE_COMPONENTS:
        first->bonus_dmg = endgame_add_bonus(first->bonus_dmg, 4);
        first->potency = endgame_add_bonus(first->potency, 2);
        first->value = endgame_add_bonus(first->value, 25);
        strcpy(first->name, "Radiant Demon Core");
        strcpy(first->affix_tag, "Upgraded");
        msg = "Created a Radiant Demon Core.";
        break;
    case TOD_CUBE_REFORGE_GEAR: {
        const int32_t bonus = 4 + (rng ? (int32_t)(tod_rng_next_u64(rng) % 7u) : 0);
        int32_t *stat = gear->kind == 5 ? &gear->bonus_arm : &gear->bonus_dmg;
        *stat = endgame_add_bonus(*stat, bonus);
        if (gear->rarity < TOD_RARITY_UNIQUE)
            ++gear->rarity;
        strcpy(gear->affix_tag, "Reforged");
        consume_from = 0;
        msg = "Reforged the gear.";
        break;
    }
    case TOD_CUBE_CRAFT_WAYSTONE:
        first->waystone_depth = first->waystone_depth > UINT32_MAX - 2u
                              ? UINT32_MAX : first->waystone_depth + 2u;
        strcpy(first->name, "Abyssal Waystone");
        msg = "Created an Abyssal Waystone.";
        break;
    case TOD_CUBE_OPEN_UBER:
        consume_from = 0;
        if (out_uber_ready)
            *out_uber_ready = true;
        msg = "The Uber lair is ready to open.";
        break;
    }
    for (size_t i = consume_from; i < needed; ++i)
        memset(ingredients[i], 0, sizeof *ingredients[i]);
    result = 0;

done:
    if (out_msg && msg_cap)
        snprintf(out_msg, msg_cap, "%s", msg);
    return result;
}
