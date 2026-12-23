/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_VFS_H
#define TOD_VFS_H

#include "vfs/lot.h"

const char *tod_vfs_component(void);

typedef enum tod_vfs_status {
  TOD_VFS_OK = 0,
  TOD_VFS_ERR_ARG,
  TOD_VFS_ERR_IO,
  TOD_VFS_ERR_SHA256,
  TOD_VFS_ERR_LOT,
  TOD_VFS_ERR_NOT_FOUND,
  TOD_VFS_ERR_NO_PAYLOAD,
  TOD_VFS_ERR_LIMIT,
  TOD_VFS_ERR_NOMEM
} tod_vfs_status;

typedef struct tod_vfs_stat {
  const char *path; /* Valid until tod_vfs_shutdown. */
  uint32_t size;
  uint32_t flags;
  size_t layer_index;
} tod_vfs_stat;

typedef struct tod_vfs tod_vfs;

/* Calls on an initialized VFS are thread-safe. Mounts synchronize with
 * lookups and reads. Complete all calls before tod_vfs_shutdown. */
tod_vfs_status tod_vfs_init(tod_vfs **out_vfs);
void tod_vfs_shutdown(tod_vfs *vfs);
const char *tod_vfs_status_str(tod_vfs_status status);

/* Optional expected_sha256_hex (64 hex chars or NULL): verified before LOT open. */
tod_vfs_status tod_vfs_mount_lot(tod_vfs *vfs, const char *path,
                                 const char *expected_sha256_hex);

size_t tod_vfs_layer_count(const tod_vfs *vfs);
bool tod_vfs_exists(const tod_vfs *vfs, const char *path);
bool tod_vfs_stat_path(const tod_vfs *vfs, const char *path, tod_vfs_stat *out_stat);
tod_vfs_status tod_vfs_read_all(const tod_vfs *vfs, const char *path,
                                size_t max_bytes, uint8_t **out_buf,
                                size_t *out_size);
size_t tod_vfs_count(const tod_vfs *vfs);
/* Visible paths are enumerated in order of first appearance across layers. */
bool tod_vfs_entry_at(const tod_vfs *vfs, size_t index, tod_vfs_stat *out_stat);

#endif
