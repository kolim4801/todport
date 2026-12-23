/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "vfs/vfs.h"

#include "core/sha256.h"
#include "platform/platform.h"
#include "vfs/vfs_hash.h"

#include <stdlib.h>
#include <string.h>

typedef struct vfs_record {
  size_t layer_index;
  size_t lot_entry_index;
  const char *path;
  uint32_t size;
  uint32_t flags;
  bool deleted;
} vfs_record;

typedef struct vfs_index {
  vfs_record *records;
  size_t record_count;
  size_t *slots; /* Zero is empty. Other values are record indices plus one. */
  size_t slot_count;
  size_t *visible;
  size_t visible_count;
} vfs_index;

struct tod_vfs {
  tod_mutex *lock;
  tod_vfs_hash_key hash_key;
  tod_lot **layers;
  size_t layer_count;
  vfs_index index;
};

const char *tod_vfs_component(void)
{
  return "vfs";
}

static bool is_separator(char byte)
{
  return byte == '/' || byte == '\\';
}

static const char *skip_separators(const char *path)
{
  while (is_separator(*path))
    ++path;
  return path;
}

static bool valid_lookup_path(const char *path)
{
  if (!*path)
    return false;
  const char *segment = path;
  for (const char *p = path;; ++p) {
    if (*p && !is_separator(*p))
      continue;
    if (p == segment ||
        (segment[0] == '.' &&
         (p == segment + 1 || (segment[1] == '.' && p == segment + 2))))
      return false;
    if (!*p)
      return true;
    segment = p + 1;
  }
}

static bool paths_equal_n(const char *a, size_t a_len, const char *b)
{
  for (size_t i = 0; i < a_len; ++i) {
    if (!b[i] || tod_vfs_normalize_path_byte((unsigned char)a[i]) !=
                 tod_vfs_normalize_path_byte((unsigned char)b[i]))
      return false;
  }
  return b[a_len] == '\0';
}

static size_t find_slot_hashed_n(const vfs_index *index, uint64_t hash,
                                 const char *path, size_t len)
{
  size_t mask = index->slot_count - 1;
  size_t slot = (size_t)hash & mask;
  while (index->slots[slot]) {
    const vfs_record *record = &index->records[index->slots[slot] - 1];
    if (paths_equal_n(path, len, skip_separators(record->path)))
      break;
    slot = (slot + 1) & mask;
  }
  return slot;
}

static size_t find_slot_n(const vfs_index *index, const tod_vfs_hash_key *key,
                          const char *path, size_t len)
{
  return find_slot_hashed_n(index, tod_vfs_hash_path_n(key, path, len), path, len);
}

static size_t find_slot(const vfs_index *index, const tod_vfs_hash_key *key,
                        const char *path)
{
  return find_slot_n(index, key, path, strlen(path));
}

static void clear_index(vfs_index *index)
{
  free(index->records);
  free(index->slots);
  free(index->visible);
}

static tod_vfs_status allocate_index(vfs_index *index, size_t capacity)
{
  if (capacity == 0)
    return TOD_VFS_OK;
  if (capacity > SIZE_MAX / sizeof(*index->records) ||
      capacity > SIZE_MAX / sizeof(*index->visible))
    return TOD_VFS_ERR_LIMIT;

  size_t slots = 2;
  while (slots / 2 < capacity) {
    if (slots > SIZE_MAX / 2)
      return TOD_VFS_ERR_LIMIT;
    slots *= 2;
  }
  if (slots > SIZE_MAX / sizeof(*index->slots))
    return TOD_VFS_ERR_LIMIT;

  index->slot_count = slots;
  index->records = malloc(capacity * sizeof(*index->records));
  index->slots = calloc(slots, sizeof(*index->slots));
  index->visible = malloc(capacity * sizeof(*index->visible));
  if (!index->records || !index->slots || !index->visible)
    return TOD_VFS_ERR_NOMEM;
  return TOD_VFS_OK;
}

static tod_vfs_status map_lot_status(tod_lot_status status)
{
  switch (status) {
  case TOD_LOT_OK:        return TOD_VFS_OK;
  case TOD_LOT_ERR_IO:    return TOD_VFS_ERR_IO;
  case TOD_LOT_ERR_LIMIT: return TOD_VFS_ERR_LIMIT;
  case TOD_LOT_ERR_NOMEM: return TOD_VFS_ERR_NOMEM;
  case TOD_LOT_ERR_SHA256: return TOD_VFS_ERR_SHA256;
  default:               return TOD_VFS_ERR_LOT;
  }
}

tod_vfs_status tod_vfs_init(tod_vfs **out_vfs)
{
  if (!out_vfs)
    return TOD_VFS_ERR_ARG;
  *out_vfs = malloc(sizeof(**out_vfs));
  if (!*out_vfs)
    return TOD_VFS_ERR_NOMEM;
  **out_vfs = (tod_vfs){0};
  (*out_vfs)->lock = tod_mutex_create();
  if (!(*out_vfs)->lock) {
    free(*out_vfs);
    *out_vfs = NULL;
    return TOD_VFS_ERR_NOMEM;
  }
  if (!tod_vfs_hash_key_init(&(*out_vfs)->hash_key)) {
    tod_mutex_destroy((*out_vfs)->lock);
    free(*out_vfs);
    *out_vfs = NULL;
    return TOD_VFS_ERR_IO;
  }
  return TOD_VFS_OK;
}

void tod_vfs_shutdown(tod_vfs *vfs)
{
  if (!vfs)
    return;
  for (size_t i = 0; i < vfs->layer_count; ++i)
    tod_lot_close(vfs->layers[i]);
  free(vfs->layers);
  clear_index(&vfs->index);
  tod_mutex_destroy(vfs->lock);
  free(vfs);
}

const char *tod_vfs_status_str(tod_vfs_status status)
{
  switch (status) {
  case TOD_VFS_OK:              return "ok";
  case TOD_VFS_ERR_ARG:         return "invalid argument";
  case TOD_VFS_ERR_IO:          return "I/O error";
  case TOD_VFS_ERR_SHA256:      return "SHA-256 mismatch";
  case TOD_VFS_ERR_LOT:         return "LOT error";
  case TOD_VFS_ERR_NOT_FOUND:   return "path not found";
  case TOD_VFS_ERR_NO_PAYLOAD:  return "entry has no payload";
  case TOD_VFS_ERR_LIMIT:       return "limit exceeded";
  case TOD_VFS_ERR_NOMEM:       return "out of memory";
  default:                     return "unknown VFS status";
  }
}

static tod_vfs_status build_index(const tod_vfs *vfs, const tod_lot *lot,
                                  vfs_index *next)
{
  const vfs_index *old = &vfs->index;
  size_t entry_count = tod_lot_count(lot);
  if (entry_count > SIZE_MAX - old->record_count)
    return TOD_VFS_ERR_LIMIT;
  tod_vfs_status status = allocate_index(next, old->record_count + entry_count);
  if (status != TOD_VFS_OK)
    return status;

  if (old->record_count) {
    memcpy(next->records, old->records, old->record_count * sizeof(*next->records));
    next->record_count = old->record_count;
    for (size_t i = 0; i < old->record_count; ++i) {
      size_t slot = find_slot(next, &vfs->hash_key,
                              skip_separators(next->records[i].path));
      next->slots[slot] = i + 1;
    }
  }

  for (size_t i = 0; i < entry_count; ++i) {
    tod_lot_entry entry;
    if (!tod_lot_entry_at(lot, i, &entry))
      return TOD_VFS_ERR_LOT;
    size_t slot = find_slot(next, &vfs->hash_key, skip_separators(entry.path));
    if (next->slots[slot] && (entry.flags & TOD_LOT_FLAG_NO_PAYLOAD) &&
        !(entry.flags & TOD_LOT_FLAG_DELETED))
      continue;
    if (!next->slots[slot])
      next->slots[slot] = ++next->record_count;
    next->records[next->slots[slot] - 1] = (vfs_record){
      .layer_index = vfs->layer_count,
      .lot_entry_index = i,
      .path = entry.path,
      .size = entry.size,
      .flags = entry.flags,
      .deleted = (entry.flags & TOD_LOT_FLAG_DELETED) != 0
    };
  }

  for (size_t i = 0; i < next->record_count; ++i) {
    if (!next->records[i].deleted)
      next->visible[next->visible_count++] = i;
  }
  for (size_t k = 0; k < next->visible_count; ++k) {
    const char *p = skip_separators(next->records[next->visible[k]].path);
    tod_vfs_hash_ctx ctx;
    tod_vfs_hash_init(&ctx, &vfs->hash_key);
    for (size_t len = 0; p[len]; ++len) {
      if (p[len] == '/') {
        size_t pref_slot = find_slot_hashed_n(next, tod_vfs_hash_finish(&ctx), p, len);
        if (next->slots[pref_slot] &&
            !next->records[next->slots[pref_slot] - 1].deleted)
          return TOD_VFS_ERR_LOT;
      }
      tod_vfs_hash_update_byte(&ctx, (unsigned char)p[len]);
    }
  }
  return TOD_VFS_OK;
}

tod_vfs_status tod_vfs_mount_lot(tod_vfs *vfs, const char *path,
                                 const char *expected_sha256_hex)
{
  if (!vfs || !path || !*path)
    return TOD_VFS_ERR_ARG;
  uint8_t expected[32];
  if (expected_sha256_hex && !tod_sha256_parse_hex(expected_sha256_hex, expected))
    return TOD_VFS_ERR_ARG;

  tod_lot *lot;
  tod_vfs_status status = map_lot_status(
      tod_lot_open_verified(path, expected_sha256_hex ? expected : NULL, &lot));
  if (status != TOD_VFS_OK)
    return status;

  if (!tod_mutex_lock(vfs->lock)) {
    tod_lot_close(lot);
    return TOD_VFS_ERR_IO;
  }

  vfs_index next = {0};
  status = build_index(vfs, lot, &next);
  if (status == TOD_VFS_OK) {
    if (vfs->layer_count == SIZE_MAX / sizeof(*vfs->layers)) {
      status = TOD_VFS_ERR_LIMIT;
    } else {
      tod_lot **layers = realloc(vfs->layers,
                                 (vfs->layer_count + 1) * sizeof(*layers));
      if (layers) {
        vfs->layers = layers;
        vfs->layers[vfs->layer_count++] = lot;
        clear_index(&vfs->index);
        vfs->index = next;
        tod_mutex_unlock(vfs->lock);
        return TOD_VFS_OK;
      }
      status = TOD_VFS_ERR_NOMEM;
    }
  }

  tod_mutex_unlock(vfs->lock);
  clear_index(&next);
  tod_lot_close(lot);
  return status;
}

static const vfs_record *find_record(const tod_vfs *vfs, const char *path)
{
  if (!vfs || !path || !vfs->index.slot_count)
    return NULL;
  path = skip_separators(path);
  if (!valid_lookup_path(path))
    return NULL;

  size_t slot = find_slot(&vfs->index, &vfs->hash_key, path);
  size_t record_id = vfs->index.slots[slot];
  if (!record_id)
    return NULL;
  const vfs_record *record = &vfs->index.records[record_id - 1];
  return record->deleted ? NULL : record;
}

static void write_stat(const vfs_record *record, tod_vfs_stat *out_stat)
{
  *out_stat = (tod_vfs_stat){
    .path = record->path,
    .size = record->size,
    .flags = record->flags,
    .layer_index = record->layer_index
  };
}

size_t tod_vfs_layer_count(const tod_vfs *vfs)
{
  if (!vfs || !tod_mutex_lock(vfs->lock))
    return 0;
  size_t count = vfs->layer_count;
  tod_mutex_unlock(vfs->lock);
  return count;
}

bool tod_vfs_exists(const tod_vfs *vfs, const char *path)
{
  if (!vfs || !tod_mutex_lock(vfs->lock))
    return false;
  bool exists = find_record(vfs, path) != NULL;
  tod_mutex_unlock(vfs->lock);
  return exists;
}

bool tod_vfs_stat_path(const tod_vfs *vfs, const char *path, tod_vfs_stat *out_stat)
{
  if (!vfs || !out_stat || !tod_mutex_lock(vfs->lock))
    return false;
  const vfs_record *record = find_record(vfs, path);
  bool found = record != NULL;
  if (found)
    write_stat(record, out_stat);
  tod_mutex_unlock(vfs->lock);
  return found;
}

tod_vfs_status tod_vfs_read_all(const tod_vfs *vfs, const char *path,
                                size_t max_bytes, uint8_t **out_buf,
                                size_t *out_size)
{
  if (out_buf)
    *out_buf = NULL;
  if (out_size)
    *out_size = 0;
  if (!vfs || !path || !out_buf || !out_size)
    return TOD_VFS_ERR_ARG;
  if (!tod_mutex_lock(vfs->lock))
    return TOD_VFS_ERR_IO;

  const vfs_record *record = find_record(vfs, path);
  if (!record) {
    tod_mutex_unlock(vfs->lock);
    return TOD_VFS_ERR_NOT_FOUND;
  }
  if (record->flags & TOD_LOT_FLAG_NO_PAYLOAD) {
    tod_mutex_unlock(vfs->lock);
    return TOD_VFS_ERR_NO_PAYLOAD;
  }

  const tod_lot *lot = vfs->layers[record->layer_index];
  tod_lot_entry entry;
  bool found = tod_lot_entry_at(lot, record->lot_entry_index, &entry);
  tod_mutex_unlock(vfs->lock);
  if (!found)
    return TOD_VFS_ERR_LOT;
  return map_lot_status(tod_lot_read_entry(lot, &entry, max_bytes, out_buf, out_size));
}

size_t tod_vfs_count(const tod_vfs *vfs)
{
  if (!vfs || !tod_mutex_lock(vfs->lock))
    return 0;
  size_t count = vfs->index.visible_count;
  tod_mutex_unlock(vfs->lock);
  return count;
}

bool tod_vfs_entry_at(const tod_vfs *vfs, size_t index, tod_vfs_stat *out_stat)
{
  if (!vfs || !out_stat || !tod_mutex_lock(vfs->lock))
    return false;
  bool found = index < vfs->index.visible_count;
  if (found)
    write_stat(&vfs->index.records[vfs->index.visible[index]], out_stat);
  tod_mutex_unlock(vfs->lock);
  return found;
}
