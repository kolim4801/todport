/* SPDX-License-Identifier: GPL-3.0-or-later */

typedef int tod_platform_fs_portable_unused;

#ifndef __linux__
#ifndef _WIN32

#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#if defined(__NetBSD__) && !defined(_NETBSD_SOURCE)
#define _NETBSD_SOURCE
#endif

#include "platform/platform.h"

#include "core/sha256.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__) || defined(__FreeBSD__)
#include <sys/acl.h>
#endif

#if defined(__APPLE__)
static bool parent_extended_acl_is_safe(acl_t acl)
{
  /* ACL_ADD_FILE and ACL_ADD_SUBDIRECTORY alias WRITE_DATA and APPEND_DATA. */
  const acl_perm_t write_perms[] = {
    ACL_ADD_FILE, ACL_ADD_SUBDIRECTORY, ACL_DELETE, ACL_DELETE_CHILD,
    ACL_WRITE_ATTRIBUTES, ACL_WRITE_EXTATTRIBUTES, ACL_WRITE_SECURITY,
    ACL_CHANGE_OWNER,
  };
  for (int entry_id = ACL_FIRST_ENTRY; ; entry_id = ACL_NEXT_ENTRY) {
    acl_entry_t entry;
    errno = 0;
    if (acl_get_entry(acl, entry_id, &entry) == -1) {
      /* Darwin reports EINVAL at the end of a valid ACL, even if empty. */
      return errno == EINVAL || errno == ENOENT || errno == 0;
    }

    acl_tag_t tag;
    if (acl_get_tag_type(entry, &tag) < 0)
      return false;
    if (tag != ACL_EXTENDED_ALLOW)
      continue;

    acl_permset_t perms;
    if (acl_get_permset(entry, &perms) < 0)
      return false;
    for (size_t i = 0; i < sizeof write_perms / sizeof write_perms[0]; ++i) {
      if (acl_get_perm_np(perms, write_perms[i]) != 0)
        return false;
    }
  }
}
#elif defined(__FreeBSD__)
static bool parent_nfs4_acl_is_safe(acl_t acl)
{
  const acl_perm_t write_perms[] = {
    ACL_ADD_FILE, ACL_ADD_SUBDIRECTORY, ACL_DELETE_CHILD, ACL_DELETE,
    ACL_WRITE_ATTRIBUTES, ACL_WRITE_NAMED_ATTRS, ACL_WRITE_ACL, ACL_WRITE_OWNER,
  };
  acl_entry_t entry;
  int rc = acl_get_entry(acl, ACL_FIRST_ENTRY, &entry);
  for (; rc == 1; rc = acl_get_entry(acl, ACL_NEXT_ENTRY, &entry)) {
    acl_entry_type_t type;
    acl_tag_t tag;
    acl_flagset_t flags;
    if (acl_get_entry_type_np(entry, &type) < 0 || acl_get_tag_type(entry, &tag) < 0)
      return false;
    if (type != ACL_ENTRY_TYPE_ALLOW || tag == ACL_USER_OBJ)
      continue;
    if (acl_get_flagset_np(entry, &flags) < 0)
      return false;
    int inherit_only = acl_get_flag_np(flags, ACL_ENTRY_INHERIT_ONLY);
    if (inherit_only < 0)
      return false;
    if (inherit_only)
      continue;

    acl_permset_t perms;
    if (acl_get_permset(entry, &perms) < 0)
      return false;
    for (size_t i = 0; i < sizeof write_perms / sizeof write_perms[0]; ++i) {
      if (acl_get_perm_np(perms, write_perms[i]) != 0)
        return false;
    }
  }
  return rc == 0;
}
#endif

tod_platform_open_status tod_platform_open_regular_ro(const char *path,
                                                     FILE **out_fp,
                                                     uint64_t *out_size)
{
  if (out_fp)
    *out_fp = NULL;
  if (out_size)
    *out_size = 0;
  if (!out_fp || !path || !*path)
    return TOD_PLATFORM_OPEN_IO;

  const char *slash = strrchr(path, '/');
  const char *name = slash ? slash + 1 : path;
  char *parent = slash ? strndup(path, (size_t)(name - path)) : NULL;
  if (slash && !parent)
    return TOD_PLATFORM_OPEN_IO;
  char *resolved = realpath(parent ? parent : ".", NULL);
  free(parent);
  if (!resolved)
    return TOD_PLATFORM_OPEN_IO;

  int parent_fd;
  do {
    parent_fd = open(resolved, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  } while (parent_fd < 0 && errno == EINTR);
  free(resolved);
  if (parent_fd < 0)
    return TOD_PLATFORM_OPEN_IO;

  /* The threat model trusts ancestor directories, root and the effective user.
   * Both lookups use the pinned immediate parent. For reads it may be owned by
   * root or the effective user, with group/other writes prohibited. */
  struct stat pre, st;
  int fd = -1;
  tod_platform_open_status status = TOD_PLATFORM_OPEN_IO;
  if (fstat(parent_fd, &st) < 0 ||
      (st.st_uid != 0 && st.st_uid != geteuid()) ||
      (st.st_mode & (S_IWGRP | S_IWOTH)) != 0)
    goto close_fds;
#if defined(__APPLE__)
  acl_t acl = acl_get_fd_np(parent_fd, ACL_TYPE_EXTENDED);
  if (acl) {
    bool safe = parent_extended_acl_is_safe(acl);
    if (acl_free(acl) != 0 || !safe)
      goto close_fds;
  } else if (errno != ENOENT) {
    goto close_fds;
  }
#elif defined(__FreeBSD__)
  const acl_type_t acl_types[] = { ACL_TYPE_NFS4, ACL_TYPE_ACCESS };
  for (size_t i = 0; i < sizeof acl_types / sizeof acl_types[0]; ++i) {
    acl_t acl = acl_get_fd_np(parent_fd, acl_types[i]);
    if (!acl) {
      if (errno == EINVAL || errno == ENOTSUP || errno == EOPNOTSUPP)
        continue;
      goto close_fds;
    }
    /* For POSIX ACLs the group mode bits reflect the ACL mask when present,
     * so the mode check already rules out effective non-owner writes. */
    bool safe = acl_types[i] == ACL_TYPE_ACCESS || parent_nfs4_acl_is_safe(acl);
    if (acl_free(acl) != 0 || !safe)
      goto close_fds;
  }
#endif
  if (fstatat(parent_fd, name, &pre, AT_SYMLINK_NOFOLLOW) < 0)
    goto close_fds;
  if (!S_ISREG(pre.st_mode)) {
    status = TOD_PLATFORM_OPEN_NOT_REGULAR;
    goto close_fds;
  }
  do {
    fd = openat(parent_fd, name,
                O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
  } while (fd < 0 && errno == EINTR);

  if (fd < 0 || fstat(fd, &st) < 0)
    goto close_fds;
  if (!S_ISREG(st.st_mode)) {
    status = TOD_PLATFORM_OPEN_NOT_REGULAR;
    goto close_fds;
  }
  if (st.st_size < 0 || st.st_dev != pre.st_dev || st.st_ino != pre.st_ino)
    goto close_fds;

  FILE *fp = fdopen(fd, "rb");
  if (!fp)
    goto close_fds;
  *out_fp = fp;
  if (out_size)
    *out_size = (uint64_t)st.st_size;
  status = TOD_PLATFORM_OPEN_OK;

close_fds:
  {
    int saved_err = errno;
    if (fd >= 0 && status != TOD_PLATFORM_OPEN_OK)
      close(fd);
    close(parent_fd);
    errno = saved_err;
  }
  return status;
}

bool tod_platform_sha256_file(const char *path, uint8_t out[32])
{
  if (!path || !out)
    return false;
  FILE *fp = NULL;
  if (tod_platform_open_regular_ro(path, &fp, NULL) != TOD_PLATFORM_OPEN_OK)
    return false;
  bool ok = tod_sha256_stream(fp, out);
  return fclose(fp) == 0 && ok;
}

bool tod_platform_random_bytes(void *out, size_t len)
{
  if (len == 0)
    return true;
  if (!out)
    return false;

  arc4random_buf(out, len);
  return true;
}

static bool resolved_in_tmp(const char *path)
{
  const char *roots[] = {"/tmp", "/private/tmp", "/var/tmp", getenv("TMPDIR")};
  for (size_t i = 0; i < sizeof roots / sizeof roots[0]; ++i) {
    if (!roots[i] || !*roots[i])
      continue;
    char *root = realpath(roots[i], NULL);
    if (!root) {
      if (errno == ENOENT || errno == ENOTDIR)
        continue;
      return true;
    }
    size_t len = strlen(root);
    bool match = strncmp(path, root, len) == 0 &&
                 (len == 1 || path[len] == '\0' || path[len] == '/');
    free(root);
    if (match)
      return true;
  }
  return false;
}

/* Tie the canonical path used for validation to the open directory. */
static char *resolve_storage_dir(int fd, const char *path)
{
  char *resolved = realpath(path, NULL);
  if (!resolved)
    return NULL;

  struct stat opened, named;
  if (fstat(fd, &opened) == 0 && stat(resolved, &named) == 0 &&
      S_ISDIR(opened.st_mode) && opened.st_dev == named.st_dev &&
      opened.st_ino == named.st_ino && !resolved_in_tmp(resolved))
    return resolved;
  free(resolved);
  return NULL;
}

static bool dirfd_in_tmp(int fd, const char *path)
{
  char *resolved = resolve_storage_dir(fd, path);
  bool in_tmp = resolved == NULL;
  free(resolved);
  return in_tmp;
}

bool tod_platform_dir_in_tmp(const char *dir_path)
{
  if (!dir_path || !*dir_path)
    return true;
  int fd = open(dir_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0)
    return true;
  bool in_tmp = dirfd_in_tmp(fd, dir_path);
  close(fd);
  return in_tmp;
}

bool tod_platform_path_in_tmp(const char *file_path)
{
  if (!file_path || !*file_path)
    return true;
  const char *slash = strrchr(file_path, '/');
  char *dir = slash ? strndup(file_path, (size_t)(slash - file_path) + 1) : NULL;
  if (slash && !dir)
    return true;
  bool in_tmp = tod_platform_dir_in_tmp(dir ? dir : ".");
  free(dir);

  if (!in_tmp) {
    char *resolved = realpath(file_path, NULL);
    if (resolved) {
      in_tmp = resolved_in_tmp(resolved);
      free(resolved);
    }
  }
  return in_tmp;
}

static int write_all_fd(int fd, const void *data, size_t len)
{
  const uint8_t *bytes = data;
  size_t written = 0;
  while (written < len) {
    size_t chunk = len - written;
    if (chunk > (size_t)SSIZE_MAX)
      chunk = (size_t)SSIZE_MAX;
    ssize_t n = write(fd, bytes + written, chunk);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      return -1;
    written += (size_t)n;
  }
  return 0;
}

static int open_validated_parent_dir(const char *path, int *out_dirfd,
                                     char base_out[200], char **out_resolved)
{
  if (!path || !*path || strcmp(path, "/tmp") == 0)
    return -1;

  for (const char *segment = path; *segment;) {
    size_t segment_len = strcspn(segment, "/");
    if (segment_len == 2 && memcmp(segment, "..", 2) == 0)
      return -1;
    segment += segment_len;
    if (*segment == '/')
      ++segment;
  }

  const char *slash = strrchr(path, '/');
  const char *base = slash ? slash + 1 : path;
  size_t base_len = strlen(base);
  if (base_len == 0 || base_len >= 200 || strcmp(base, ".") == 0 || strcmp(base, "..") == 0)
    return -1;

  char *dir = slash ? strndup(path, (size_t)(slash - path) + 1) : NULL;
  if (slash && !dir)
    return -1;
  const char *parent = dir ? dir : ".";
  int dirfd = open(parent, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  char *resolved = dirfd >= 0 ? resolve_storage_dir(dirfd, parent) : NULL;
  free(dir);
  if (dirfd < 0)
    return -1;
  if (!resolved) {
    close(dirfd);
    return -1;
  }

  if (out_resolved)
    *out_resolved = resolved;
  else
    free(resolved);
  memcpy(base_out, base, base_len + 1);
  *out_dirfd = dirfd;
  return 0;
}

int tod_platform_ensure_dir(const char *dir_path)
{
  if (!dir_path || !*dir_path)
    return -1;

  char path[512];
  size_t len = strnlen(dir_path, sizeof path);
  if (len == sizeof path)
    return -1;
  while (len > 1 && dir_path[len - 1] == '/')
    --len;
  memcpy(path, dir_path, len);
  path[len] = '\0';

  if (strcmp(path, ".") == 0)
    return tod_platform_dir_in_tmp(".") ? -1 : 0;

  int parent_fd;
  char base[200];
  if (open_validated_parent_dir(path, &parent_fd, base, NULL) != 0)
    return -1;
  if (mkdirat(parent_fd, base, 0700) != 0 && errno != EEXIST) {
    close(parent_fd);
    return -1;
  }

  int dfd = openat(parent_fd, base, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  close(parent_fd);
  if (dfd < 0)
    return -1;

  struct stat st;
  bool valid = fstat(dfd, &st) == 0 && S_ISDIR(st.st_mode) &&
               st.st_uid == geteuid() && !dirfd_in_tmp(dfd, path);
  close(dfd);
  return valid ? 0 : -1;
}

static bool random_hex(char out[17])
{
  static const char hex[] = "0123456789abcdef";
  uint8_t random[8];
  if (!tod_platform_random_bytes(random, sizeof random))
    return false;
  for (size_t i = 0; i < sizeof random; ++i) {
    out[2 * i] = hex[random[i] >> 4];
    out[2 * i + 1] = hex[random[i] & 15];
  }
  out[16] = '\0';
  return true;
}

static uint8_t *read_buffer_fd(int fd, size_t len, bool require_eof)
{
  uint8_t *data = malloc(len ? len : 1);
  if (!data)
    return NULL;

  size_t used = 0;
  while (used < len) {
    size_t chunk = len - used;
    if (chunk > (size_t)SSIZE_MAX)
      chunk = (size_t)SSIZE_MAX;
    ssize_t n = read(fd, data + used, chunk);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      goto fail;
    used += (size_t)n;
  }
  if (require_eof) {
    uint8_t extra;
    ssize_t n;
    do {
      n = read(fd, &extra, 1);
    } while (n < 0 && errno == EINTR);
    if (n != 0)
      goto fail;
  }
  return data;

fail:
  free(data);
  return NULL;
}

int tod_platform_read_file(const char *path, size_t max_bytes,
                           uint8_t **out_data, size_t *out_len)
{
  if (!path || !out_data || !out_len || max_bytes == 0)
    return -1;

  FILE *fp;
  uint64_t sz;
  if (tod_platform_open_regular_ro(path, &fp, &sz) != TOD_PLATFORM_OPEN_OK)
    return -1;
  if (sz > max_bytes) {
    fclose(fp);
    return -1;
  }

  size_t len = (size_t)sz;
  uint8_t *data = read_buffer_fd(fileno(fp), len, false);
  if (fclose(fp) != 0 || !data) {
    free(data);
    return -1;
  }
  *out_data = data;
  *out_len = len;
  return 0;
}

struct tod_platform_reserved_file {
  int parent_fd;
  int dirfd;
  int fd;
  dev_t subdir_dev;
  ino_t subdir_ino;
  dev_t dev;
  ino_t ino;
  char subdir[64];
  char base[200];
  char display_path[512];
};

static bool regular_inode(const struct stat *st, dev_t dev, ino_t ino)
{
  return S_ISREG(st->st_mode) && st->st_dev == dev && st->st_ino == ino;
}

static bool regular_inode_at(int dirfd, const char *base, dev_t dev, ino_t ino)
{
  struct stat st;
  return fstatat(dirfd, base, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
         regular_inode(&st, dev, ino);
}

int tod_platform_write_atomic(const char *path, const void *data, size_t len)
{
  int dirfd;
  char base[200];
  char *dir;
  if ((!data && len > 0) || open_validated_parent_dir(path, &dirfd, base, &dir) != 0)
    return -1;

  char tmp_path[PATH_MAX];
  const char *template = strncmp(base, ".todtmp.", sizeof ".todtmp." - 1) == 0
                         ? ".todtmp-alt.XXXXXX" : ".todtmp.XXXXXX";
  int n = snprintf(tmp_path, sizeof tmp_path, "%s%s%s", dir,
                   strcmp(dir, "/") == 0 ? "" : "/", template);
  free(dir);
  int result = -1;
  if (n < 0 || (size_t)n >= sizeof tmp_path)
    goto close_dir;

  int fd = mkstemp(tmp_path);
  if (fd < 0)
    goto close_dir;

  const char *tmp = strrchr(tmp_path, '/') + 1;
  struct stat st;
  bool identified = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
  /* Verify that mkstemp used the open parent before writing to its file. */
  bool synced = identified && regular_inode_at(dirfd, tmp, st.st_dev, st.st_ino) &&
                fcntl(fd, F_SETFD, FD_CLOEXEC) == 0 &&
                write_all_fd(fd, data, len) == 0 && fsync(fd) == 0;
  int closed = close(fd);
  if (synced && closed == 0 && regular_inode_at(dirfd, tmp, st.st_dev, st.st_ino) &&
      renameat(dirfd, tmp, dirfd, base) == 0) {
    if (fsync(dirfd) == 0)
      result = 0;
  } else if (identified) {
    if (regular_inode_at(dirfd, tmp, st.st_dev, st.st_ino))
      unlinkat(dirfd, tmp, 0);
    else if (regular_inode_at(AT_FDCWD, tmp_path, st.st_dev, st.st_ino))
      unlink(tmp_path);
  }

close_dir:
  if (close(dirfd) != 0)
    return -1;
  return result;
}

static bool reserved_subdir_matches(const tod_platform_reserved_file *rf)
{
  struct stat st;
  return fstatat(rf->parent_fd, rf->subdir, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
         S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 0077) == 0 &&
         st.st_dev == rf->subdir_dev && st.st_ino == rf->subdir_ino;
}

struct tod_platform_lock {
  int fd;
};

tod_platform_lock *tod_platform_lock_acquire(const char *lock_path)
{
  int dirfd;
  char base[200];
  if (open_validated_parent_dir(lock_path, &dirfd, base, NULL) != 0)
    return NULL;

  int fd = openat(dirfd, base, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
  close(dirfd);
  if (fd < 0)
    return NULL;

  struct stat st;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
      st.st_uid != geteuid()) {
    close(fd);
    return NULL;
  }

  int result;
  do {
    result = flock(fd, LOCK_EX | LOCK_NB);
  } while (result != 0 && errno == EINTR);
  if (result != 0) {
    close(fd);
    return NULL;
  }

  tod_platform_lock *lk = malloc(sizeof *lk);
  if (!lk) {
    close(fd);
    return NULL;
  }
  lk->fd = fd;
  return lk;
}

void tod_platform_lock_release(tod_platform_lock *lk)
{
  if (!lk)
    return;
  (void)flock(lk->fd, LOCK_UN);
  close(lk->fd);
  free(lk);
}

static int create_reserved_file(tod_platform_reserved_file *rf)
{
  int fd = openat(rf->dirfd, rf->base,
                  O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (fd < 0)
    return -1;

  struct stat st;
  if (fstat(fd, &st) == 0) {
    if (S_ISREG(st.st_mode) && st.st_uid == geteuid()) {
      rf->fd = fd;
      rf->dev = st.st_dev;
      rf->ino = st.st_ino;
      return 0;
    }
    if (regular_inode_at(rf->dirfd, rf->base, st.st_dev, st.st_ino))
      unlinkat(rf->dirfd, rf->base, 0);
  }
  close(fd);
  return -1;
}

tod_platform_reserved_file *tod_platform_reserve_temp(const char *const *dirs,
                                                      size_t dir_count,
                                                      const char *prefix)
{
  if (!dirs || dir_count == 0 || !prefix)
    return NULL;
  size_t prefix_len = strlen(prefix);
  if (prefix_len == 0 || prefix_len > 32 || strcmp(prefix, ".") == 0 ||
      strcmp(prefix, "..") == 0 ||
      strspn(prefix, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") != prefix_len)
    return NULL;

  tod_platform_reserved_file *rf = calloc(1, sizeof *rf);
  if (!rf)
    return NULL;
  memcpy(rf->base, "smoke.todsav", sizeof "smoke.todsav");
  for (size_t i = 0; i < dir_count; ++i) {
    const char *dir = dirs[i];
    if (!dir || !*dir)
      continue;
    rf->parent_fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (rf->parent_fd < 0)
      continue;
    if (dirfd_in_tmp(rf->parent_fd, dir)) {
      close(rf->parent_fd);
      continue;
    }

    for (int attempt = 0; attempt < 4; ++attempt) {
      char suffix[17];
      if (!random_hex(suffix))
        break;
      snprintf(rf->subdir, sizeof rf->subdir, "%.32s_%s", prefix, suffix);
      char subdir_path[PATH_MAX];
      int n = snprintf(subdir_path, sizeof subdir_path, "%s%s%s", dir,
                       dir[strlen(dir) - 1] == '/' ? "" : "/", rf->subdir);
      if (n < 0 || (size_t)n >= sizeof subdir_path)
        break;
      if (mkdirat(rf->parent_fd, rf->subdir, 0700) != 0) {
        if (errno == EEXIST)
          continue;
        break;
      }

      rf->dirfd = openat(rf->parent_fd, rf->subdir,
                         O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
      if (rf->dirfd < 0)
        break;
      struct stat dst;
      if (fstat(rf->dirfd, &dst) == 0) {
        rf->subdir_dev = dst.st_dev;
        rf->subdir_ino = dst.st_ino;
        if (S_ISDIR(dst.st_mode) && dst.st_uid == geteuid() &&
            (dst.st_mode & 0077) == 0 && !dirfd_in_tmp(rf->dirfd, subdir_path) &&
            create_reserved_file(rf) == 0) {
          snprintf(rf->display_path, sizeof rf->display_path, "%s%s%s/%s",
                   dir, dir[strlen(dir) - 1] == '/' ? "" : "/", rf->subdir, rf->base);
          return rf;
        }
        if (dst.st_uid == geteuid() && (dst.st_mode & 0077) == 0 &&
            reserved_subdir_matches(rf))
          unlinkat(rf->parent_fd, rf->subdir, AT_REMOVEDIR);
      }
      close(rf->dirfd);
      break;
    }
    close(rf->parent_fd);
  }
  free(rf);
  return NULL;
}

const char *tod_platform_reserved_path(const tod_platform_reserved_file *rf)
{
  return rf ? rf->display_path : NULL;
}

int tod_platform_reserved_write(tod_platform_reserved_file *rf, const void *data, size_t len)
{
  if (!rf || rf->dirfd < 0 || rf->fd < 0 || (!data && len > 0) ||
      rf->parent_fd < 0 || !reserved_subdir_matches(rf))
    return -1;
  struct stat fst;
  if (fstat(rf->fd, &fst) != 0 || !regular_inode(&fst, rf->dev, rf->ino) ||
      fst.st_nlink < 1 || !regular_inode_at(rf->dirfd, rf->base, rf->dev, rf->ino))
    return -1;

  char tmp[] = ".todtmp.0000000000000000";
  if (!random_hex(tmp + 8))
    return -1;
  int tmp_fd = openat(rf->dirfd, tmp,
                      O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (tmp_fd < 0)
    return -1;

  struct stat new_st;
  if (write_all_fd(tmp_fd, data, len) != 0 || fsync(tmp_fd) != 0 ||
      fstat(tmp_fd, &new_st) != 0 ||
      !regular_inode_at(rf->dirfd, rf->base, rf->dev, rf->ino) ||
      renameat(rf->dirfd, tmp, rf->dirfd, rf->base) != 0) {
    close(tmp_fd);
    unlinkat(rf->dirfd, tmp, 0);
    return -1;
  }
  close(rf->fd);
  rf->fd = tmp_fd;
  rf->dev = new_st.st_dev;
  rf->ino = new_st.st_ino;
  return fsync(rf->dirfd) == 0 ? 0 : -1;
}

int tod_platform_reserved_read(tod_platform_reserved_file *rf,
                               size_t max_bytes, uint8_t **out_data, size_t *out_len)
{
  if (out_data)
    *out_data = NULL;
  if (out_len)
    *out_len = 0;
  if (!rf || rf->dirfd < 0 || !out_data || !out_len || max_bytes == 0 ||
      rf->parent_fd < 0 || !reserved_subdir_matches(rf) ||
      !regular_inode_at(rf->dirfd, rf->base, rf->dev, rf->ino))
    return -1;

  int rfd = openat(rf->dirfd, rf->base,
                   O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
  if (rfd < 0)
    return -1;
  struct stat rst;
  if (fstat(rfd, &rst) != 0 || !regular_inode(&rst, rf->dev, rf->ino) ||
      rst.st_size < 0 || (uint64_t)rst.st_size > max_bytes) {
    close(rfd);
    return -1;
  }
  size_t len = (size_t)rst.st_size;
  uint8_t *data = read_buffer_fd(rfd, len, true);
  if (close(rfd) != 0 || !data) {
    free(data);
    return -1;
  }
  *out_data = data;
  *out_len = len;
  return 0;
}

int tod_platform_reserved_cleanup(tod_platform_reserved_file *rf)
{
  if (!rf)
    return 0;

  int rc = 0;
  struct stat fst, after;
  if (rf->fd < 0 || rf->dirfd < 0 || rf->parent_fd < 0 || !reserved_subdir_matches(rf) ||
      fstat(rf->fd, &fst) != 0 || !regular_inode(&fst, rf->dev, rf->ino) ||
      fst.st_nlink != 1 || !regular_inode_at(rf->dirfd, rf->base, rf->dev, rf->ino) ||
      unlinkat(rf->dirfd, rf->base, 0) != 0 || fstat(rf->fd, &after) != 0 ||
      after.st_nlink != 0)
    rc = -1;
  if (rf->fd >= 0 && close(rf->fd) != 0)
    rc = -1;
  if (rf->parent_fd >= 0 &&
      (!reserved_subdir_matches(rf) || unlinkat(rf->parent_fd, rf->subdir, AT_REMOVEDIR) != 0))
    rc = -1;
  if (rf->dirfd >= 0 && close(rf->dirfd) != 0)
    rc = -1;
  if (rf->parent_fd >= 0 && close(rf->parent_fd) != 0)
    rc = -1;
  free(rf);
  return rc;
}

#endif /* !_WIN32 */

#ifdef _WIN32
#include "platform/platform.h"
#include "core/sha256.h"

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <fcntl.h>
#include <io.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define WIN_FILE_SHARE (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)

/* Native file API types, independent of the SDK's winternl.h. */
typedef struct {
  USHORT Length;
  USHORT MaximumLength;
  PWSTR Buffer;
} win_nt_unicode_string;

typedef struct {
  ULONG Length;
  HANDLE RootDirectory;
  win_nt_unicode_string *ObjectName;
  ULONG Attributes;
  PVOID SecurityDescriptor;
  PVOID SecurityQualityOfService;
} win_nt_object_attributes;

typedef struct {
  union {
    LONG Status;
    PVOID Pointer;
  } result;
  ULONG_PTR Information;
} win_nt_io_status_block;

enum {
  WIN_NT_CASE_INSENSITIVE = 0x40,
  WIN_NT_CREATE = 2,
  WIN_NT_OPEN_IF = 3,
  WIN_NT_DIRECTORY_FILE = 0x01,
  WIN_NT_SYNCHRONOUS_IO_NONALERT = 0x20,
  WIN_NT_NON_DIRECTORY_FILE = 0x40,
  WIN_NT_OPEN_REPARSE_POINT = 0x00200000
};

#define WIN_NT_NAME_COLLISION ((LONG)0xc0000035L)

static bool win_is_child_name(const wchar_t *name)
{
  return *name && wcscmp(name, L".") != 0 && wcscmp(name, L"..") != 0 &&
         !wcspbrk(name, L"\\/:");
}

static HANDLE win_open_child(HANDLE parent, const wchar_t *child, DWORD access, DWORD share,
                             ULONG disposition, bool directory,
                             const SECURITY_ATTRIBUTES *security, LONG *out_status)
{
  if (out_status) *out_status = 0;
  size_t chars = wcslen(child);
  if (chars >= USHRT_MAX / sizeof *child || !win_is_child_name(child))
    return INVALID_HANDLE_VALUE;

  typedef LONG (NTAPI *nt_create_file_fn)(PHANDLE, ACCESS_MASK, win_nt_object_attributes *,
                                          win_nt_io_status_block *, PLARGE_INTEGER, ULONG,
                                          ULONG, ULONG, ULONG, PVOID, ULONG);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  FARPROC proc = ntdll ? GetProcAddress(ntdll, "NtCreateFile") : NULL;
  nt_create_file_fn create_file = NULL;
  if (sizeof create_file == sizeof proc) memcpy(&create_file, &proc, sizeof create_file);
  if (!create_file) return INVALID_HANDLE_VALUE;

  USHORT bytes = (USHORT)(chars * sizeof *child);
  win_nt_unicode_string name = { bytes, (USHORT)(bytes + sizeof *child), (PWSTR)child };
  win_nt_object_attributes attr = {
    sizeof attr, parent, &name, WIN_NT_CASE_INSENSITIVE,
    security ? security->lpSecurityDescriptor : NULL, NULL
  };
  win_nt_io_status_block io;
  HANDLE h = INVALID_HANDLE_VALUE;
  ULONG options = WIN_NT_OPEN_REPARSE_POINT | WIN_NT_SYNCHRONOUS_IO_NONALERT |
                  (directory ? WIN_NT_DIRECTORY_FILE : WIN_NT_NON_DIRECTORY_FILE);
  LONG status = create_file(&h, access | SYNCHRONIZE, &attr, &io, NULL, FILE_ATTRIBUTE_NORMAL,
                            share, disposition, options, NULL, 0);
  if (out_status) *out_status = status;
  return status >= 0 ? h : INVALID_HANDLE_VALUE;
}

static wchar_t *utf8_to_wide(const char *s)
{
  if (!s || !*s)
    return NULL;
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
  if (!n)
    return NULL;
  wchar_t *w = malloc((size_t)n * sizeof *w);
  if (w && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n)) {
    free(w);
    w = NULL;
  }
  return w;
}

static bool win_is_path_separator(wchar_t c)
{
  return c == L'\\' || c == L'/';
}

static bool win_has_drive_letter(const wchar_t *path)
{
  return ((path[0] >= L'A' && path[0] <= L'Z') ||
          (path[0] >= L'a' && path[0] <= L'z')) && path[1] == L':';
}

static bool win_path_is_filesystem(const wchar_t *path)
{
  const wchar_t *unc = NULL;
  if (win_is_path_separator(path[0]) && win_is_path_separator(path[1])) {
    if (path[2] == L'.' && win_is_path_separator(path[3])) return false;
    if (path[2] == L'?' && win_is_path_separator(path[3])) {
      path += 4;
      if (_wcsnicmp(path, L"UNC\\", 4) == 0) unc = path + 4;
      else if (!win_has_drive_letter(path) || path[2] != L'\\') return false;
    } else {
      unc = path + 2;
    }
  }
  if (unc) {
    size_t server_len = wcscspn(unc, L"\\/");
    if (!server_len || !unc[server_len]) return false;
    const wchar_t *share = unc + server_len + 1;
    int share_len = (int)wcscspn(share, L"\\/");
    if (!share_len || CompareStringOrdinal(share, share_len, L"pipe", 4, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(share, share_len, L"mailslot", 8, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(share, share_len, L"IPC$", 4, TRUE) == CSTR_EQUAL)
      return false;
  } else if (win_has_drive_letter(path)) {
    path += 2;
  }

  const wchar_t *end = path + wcslen(path);
  while (end > path && win_is_path_separator(end[-1])) --end;
  const wchar_t *name = end;
  while (name > path && !win_is_path_separator(name[-1])) --name;
  size_t len = wcscspn(name, L".:\\/");
  while (len && name[len - 1] == L' ') --len;
  if (len == 3 && (_wcsnicmp(name, L"CON", 3) == 0 || _wcsnicmp(name, L"PRN", 3) == 0 ||
                   _wcsnicmp(name, L"AUX", 3) == 0 || _wcsnicmp(name, L"NUL", 3) == 0))
    return false;
  if ((len == 6 && CompareStringOrdinal(name, 6, L"CONIN$", 6, TRUE) == CSTR_EQUAL) ||
      (len == 7 && CompareStringOrdinal(name, 7, L"CONOUT$", 7, TRUE) == CSTR_EQUAL))
    return false;
  if (len == 4 && (_wcsnicmp(name, L"COM", 3) == 0 || _wcsnicmp(name, L"LPT", 3) == 0) &&
      ((name[3] >= L'1' && name[3] <= L'9') || wcschr(L"\u00b9\u00b2\u00b3", name[3])))
    return false;
  return true;
}

tod_platform_open_status tod_platform_open_regular_ro(const char *path,
                                                     FILE **out_fp,
                                                     uint64_t *out_size)
{
  if (out_fp) *out_fp = NULL;
  if (out_size) *out_size = 0;
  if (!out_fp) return TOD_PLATFORM_OPEN_IO;
  wchar_t *w = utf8_to_wide(path);
  if (!w) return TOD_PLATFORM_OPEN_IO;
  const DWORD non_regular = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
                            FILE_ATTRIBUTE_DEVICE;
  WIN32_FILE_ATTRIBUTE_DATA attrs;
  if (!win_path_is_filesystem(w)) {
    free(w);
    return TOD_PLATFORM_OPEN_NOT_REGULAR;
  }
  if (!GetFileAttributesExW(w, GetFileExInfoStandard, &attrs)) {
    free(w);
    return TOD_PLATFORM_OPEN_IO;
  }
  if (attrs.dwFileAttributes & non_regular) {
    free(w);
    return TOD_PLATFORM_OPEN_NOT_REGULAR;
  }
  HANDLE h = CreateFileW(w, GENERIC_READ, WIN_FILE_SHARE, NULL, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
  free(w);
  if (h == INVALID_HANDLE_VALUE) return TOD_PLATFORM_OPEN_IO;
  BY_HANDLE_FILE_INFORMATION info;
  LARGE_INTEGER size;
  if (!GetFileInformationByHandle(h, &info)) {
    CloseHandle(h);
    return TOD_PLATFORM_OPEN_IO;
  }
  if ((info.dwFileAttributes & non_regular) || GetFileType(h) != FILE_TYPE_DISK) {
    CloseHandle(h);
    return TOD_PLATFORM_OPEN_NOT_REGULAR;
  }
  if (!GetFileSizeEx(h, &size) || size.QuadPart < 0) {
    CloseHandle(h);
    return TOD_PLATFORM_OPEN_IO;
  }
  int fd = _open_osfhandle((intptr_t)h, _O_RDONLY | _O_BINARY);
  if (fd < 0) {
    CloseHandle(h);
    return TOD_PLATFORM_OPEN_IO;
  }
  FILE *fp = _fdopen(fd, "rb");
  if (!fp) {
    _close(fd);
    return TOD_PLATFORM_OPEN_IO;
  }
  *out_fp = fp;
  if (out_size) *out_size = (uint64_t)size.QuadPart;
  return TOD_PLATFORM_OPEN_OK;
}

bool tod_platform_sha256_file(const char *path, uint8_t out[32])
{
  if (!path || !out) return false;
  FILE *fp = NULL;
  if (tod_platform_open_regular_ro(path, &fp, NULL) != TOD_PLATFORM_OPEN_OK)
    return false;
  bool ok = tod_sha256_stream(fp, out);
  return fclose(fp) == 0 && ok;
}

bool tod_platform_random_bytes(void *out, size_t len)
{
  if (!len) return true;
  if (!out) return false;
  HMODULE lib = LoadLibraryW(L"advapi32.dll");
  if (!lib) return false;
  typedef BOOLEAN (WINAPI *random_fn)(PVOID, ULONG);
  FARPROC proc = GetProcAddress(lib, "SystemFunction036");
  random_fn random = NULL;
  if (sizeof random == sizeof proc) memcpy(&random, &proc, sizeof random);
  bool ok = random != NULL;
  unsigned char *p = out;
  while (ok && len) {
    ULONG n = len > 0xffffffffUL ? 0xffffffffUL : (ULONG)len;
    if (!random(p, n)) ok = false;
    else { p += n; len -= n; }
  }
  FreeLibrary(lib);
  return ok;
}

static HANDLE win_open_existing(const wchar_t *path, bool directory, DWORD access, DWORD share)
{
  HANDLE h = CreateFileW(path, access, share,
                         NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
  if (h == INVALID_HANDLE_VALUE) return h;
  BY_HANDLE_FILE_INFORMATION info;
  if (!GetFileInformationByHandle(h, &info) ||
      (directory && !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))) {
    CloseHandle(h);
    return INVALID_HANDLE_VALUE;
  }
  return h;
}

/* Resolve existing paths through a handle so junctions cannot hide the temp root. */
static wchar_t *win_final_path(HANDLE h)
{
  DWORD n = GetFinalPathNameByHandleW(h, NULL, 0, FILE_NAME_NORMALIZED);
  wchar_t *result = n ? malloc(((size_t)n + 1) * sizeof *result) : NULL;
  if (result) {
    DWORD got = GetFinalPathNameByHandleW(h, result, n + 1, FILE_NAME_NORMALIZED);
    if (!got || got > n) { free(result); result = NULL; }
  }
  return result;
}

static bool win_resolved_in_tmp(const wchar_t *resolved)
{
  if (!resolved) return true;
  DWORD n = GetTempPathW(0, NULL);
  if (!n) return true;
  wchar_t *temp = malloc(((size_t)n + 1) * sizeof *temp);
  if (!temp) return true;
  DWORD got = GetTempPathW(n + 1, temp);
  if (!got || got > n) { free(temp); return true; }
  HANDLE h = win_open_existing(temp, true, 0, WIN_FILE_SHARE);
  free(temp);
  if (h == INVALID_HANDLE_VALUE) return true;
  wchar_t *root = win_final_path(h);
  CloseHandle(h);
  if (!root) return true;
  size_t len = wcslen(root);
  while (len > 0 && (root[len - 1] == L'\\' || root[len - 1] == L'/'))
    root[--len] = L'\0';
  bool match = _wcsnicmp(root, resolved, len) == 0 &&
               (resolved[len] == L'\0' || resolved[len] == L'\\' || resolved[len] == L'/');
  free(root);
  return match;
}

static bool win_handle_in_tmp(HANDLE h)
{
  wchar_t *resolved = win_final_path(h);
  bool result = win_resolved_in_tmp(resolved);
  free(resolved);
  return result;
}

static bool wide_in_tmp(const wchar_t *path, bool directory)
{
  HANDLE h = win_open_existing(path, directory, 0, WIN_FILE_SHARE);
  if (h == INVALID_HANDLE_VALUE) return true;
  bool result = win_handle_in_tmp(h);
  CloseHandle(h);
  return result;
}

bool tod_platform_dir_in_tmp(const char *dir_path)
{
  wchar_t *w = utf8_to_wide(dir_path);
  if (!w) return true;
  bool result = wide_in_tmp(w, true);
  free(w);
  return result;
}

bool tod_platform_path_in_tmp(const char *file_path)
{
  wchar_t *w = utf8_to_wide(file_path);
  if (!w) return true;
  wchar_t *slash = wcsrchr(w, L'\\');
  wchar_t *other = wcsrchr(w, L'/');
  if (!slash || (other && other > slash)) slash = other;
  wchar_t *dir = NULL;
  if (slash) {
    size_t n = (size_t)(slash - w) + 1;
    dir = malloc((n + 1) * sizeof *dir);
    if (!dir) { free(w); return true; }
    wmemcpy(dir, w, n);
    dir[n] = L'\0';
  }
  bool result = wide_in_tmp(dir ? dir : L".", true);
  if (!result) {
    DWORD attr = GetFileAttributesW(w);
    if (attr != INVALID_FILE_ATTRIBUTES)
      result = wide_in_tmp(w, false);
    else if (GetLastError() != ERROR_FILE_NOT_FOUND)
      result = true;
  }
  free(dir);
  free(w);
  return result;
}

int tod_platform_read_file(const char *path, size_t max_bytes,
                           uint8_t **out_data, size_t *out_len)
{
  if (!path || !out_data || !out_len || !max_bytes) return -1;
  FILE *fp;
  uint64_t size;
  if (tod_platform_open_regular_ro(path, &fp, &size) != TOD_PLATFORM_OPEN_OK)
    return -1;
  if (size > max_bytes) { fclose(fp); return -1; }
  size_t len = (size_t)size;
  uint8_t *data = malloc(len ? len : 1);
  bool ok = data && (len == 0 || fread(data, 1, len, fp) == len);
  if (fclose(fp) != 0) ok = false;
  if (!ok) { free(data); return -1; }
  *out_data = data;
  *out_len = len;
  return 0;
}

static wchar_t *win_full_path(const wchar_t *path, wchar_t **base)
{
  DWORD n = GetFullPathNameW(path, 0, NULL, NULL);
  wchar_t *full = n ? malloc(((size_t)n + 1) * sizeof *full) : NULL;
  if (!full) return NULL;
  DWORD got = GetFullPathNameW(path, n + 1, full, base);
  if (!got || got > n) {
    free(full);
    return NULL;
  }
  return full;
}

static wchar_t *win_validated_child(const wchar_t *path, HANDLE *out_parent)
{
  wchar_t *base = NULL;
  wchar_t *full = win_full_path(path, &base);
  if (!full) return NULL;
  if (!base || base == full || !win_is_child_name(base)) {
    free(full);
    return NULL;
  }
  wchar_t first = *base;
  *base = L'\0';
  HANDLE parent = win_open_existing(full, true, FILE_LIST_DIRECTORY, FILE_SHARE_READ);
  *base = first;
  if (parent == INVALID_HANDLE_VALUE || win_handle_in_tmp(parent)) {
    if (parent != INVALID_HANDLE_VALUE) CloseHandle(parent);
    free(full);
    return NULL;
  }
  wmemmove(full, base, wcslen(base) + 1);
  *out_parent = parent;
  return full;
}

static wchar_t *win_join_child(const wchar_t *dir, const wchar_t *child)
{
  size_t dir_len = wcslen(dir);
  size_t child_len = wcslen(child);
  if (dir_len && dir[dir_len - 1] == L'\\') --dir_len;
  if (dir_len + child_len > SIZE_MAX / sizeof(wchar_t) - 2) return NULL;
  wchar_t *path = malloc((dir_len + child_len + 2) * sizeof *path);
  if (!path) return NULL;
  wmemcpy(path, dir, dir_len);
  path[dir_len] = L'\\';
  wmemcpy(path + dir_len + 1, child, child_len + 1);
  return path;
}

static bool win_parent_is_safe(HANDLE parent, const wchar_t *path)
{
  wchar_t *dir = win_final_path(parent);
  bool ok = false;
  if (!win_resolved_in_tmp(dir)) {
    size_t dir_len = wcslen(dir);
    if (dir_len && dir[dir_len - 1] == L'\\') --dir_len;
    ok = dir_len == (size_t)(wcsrchr(path, L'\\') - path) &&
         wmemcmp(dir, path, dir_len) == 0;
  }
  free(dir);
  return ok;
}

struct tod_platform_reserved_file {
  HANDLE directory;
  wchar_t *wide_path;
  char *path;
  BY_HANDLE_FILE_INFORMATION id;
};

struct tod_platform_lock { HANDLE handle; };

static volatile LONG temp_counter;
static const wchar_t reserved_name[] = L"data";

typedef struct {
  TOKEN_USER user;
  DWORD sid[SECURITY_MAX_SID_SIZE / sizeof(DWORD)];
} win_token_user;

static bool win_get_token_user(win_token_user *user)
{
  HANDLE token;
  DWORD size;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  bool have_user = GetTokenInformation(token, TokenUser, user, sizeof *user, &size);
  CloseHandle(token);
  return have_user;
}

static bool win_private_security(SECURITY_ATTRIBUTES *attributes)
{
  win_token_user user;
  if (!win_get_token_user(&user)) return false;
  /* Wine maps file permissions using the concrete owner SID. */
  wchar_t *sid;
  if (!ConvertSidToStringSidW(user.user.User.Sid, &sid)) return false;
  wchar_t sddl[512];
  int len = swprintf(sddl, sizeof sddl / sizeof *sddl,
                     L"O:%lsD:P(A;;FA;;;%ls)(A;;FA;;;SY)", sid, sid);
  LocalFree(sid);
  PSECURITY_DESCRIPTOR descriptor;
  if (len < 0 || (size_t)len >= sizeof sddl / sizeof *sddl ||
      !ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1,
                                                             &descriptor, NULL))
    return false;
  *attributes = (SECURITY_ATTRIBUTES){ sizeof *attributes, descriptor, FALSE };
  return true;
}

static bool win_sid_is_trusted(PSID sid, PSID user, PSID trusted_installer)
{
  return EqualSid(sid, user) || IsWellKnownSid(sid, WinLocalSystemSid) ||
         IsWellKnownSid(sid, WinBuiltinAdministratorsSid) ||
         EqualSid(sid, trusted_installer);
}

static bool win_ace_is_safe(const ACE_HEADER *ace, PSID user, PSID trusted_installer)
{
  size_t sid_offset = offsetof(ACCESS_ALLOWED_ACE, SidStart);
  switch (ace->AceType) {
  case ACCESS_DENIED_ACE_TYPE:
  case ACCESS_DENIED_OBJECT_ACE_TYPE:
  case ACCESS_DENIED_CALLBACK_ACE_TYPE:
  case ACCESS_DENIED_CALLBACK_OBJECT_ACE_TYPE:
    return true;
  case ACCESS_ALLOWED_ACE_TYPE:
  case ACCESS_ALLOWED_CALLBACK_ACE_TYPE:
    break;
  case ACCESS_ALLOWED_OBJECT_ACE_TYPE:
  case ACCESS_ALLOWED_CALLBACK_OBJECT_ACE_TYPE: {
    const ACCESS_ALLOWED_OBJECT_ACE *object = (const ACCESS_ALLOWED_OBJECT_ACE *)ace;
    sid_offset = offsetof(ACCESS_ALLOWED_OBJECT_ACE, ObjectType);
    if (ace->AceSize < sid_offset) return false;
    if (object->Flags & ACE_OBJECT_TYPE_PRESENT) sid_offset += sizeof(GUID);
    if (object->Flags & ACE_INHERITED_OBJECT_TYPE_PRESENT) sid_offset += sizeof(GUID);
    break;
  }
  default:
    return false;
  }

  /* Inherit-only entries, including CREATOR OWNER, grant no access here. */
  if (ace->AceFlags & INHERIT_ONLY_ACE) return true;
  if (ace->AceSize < sid_offset + offsetof(SID, SubAuthority)) return false;
  const SID *sid = (const SID *)((const unsigned char *)ace + sid_offset);
  if (ace->AceSize - sid_offset < GetSidLengthRequired(sid->SubAuthorityCount) ||
      !IsValidSid((PSID)sid))
    return false;

  const DWORD writes = FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_WRITE_DATA |
                       FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES | DELETE |
                       FILE_DELETE_CHILD | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL;
  return !(((const ACCESS_ALLOWED_ACE *)ace)->Mask & writes) ||
         win_sid_is_trusted((PSID)sid, user, trusted_installer);
}

static bool win_dir_is_private(HANDLE h)
{
  BY_HANDLE_FILE_INFORMATION info;
  if (!GetFileInformationByHandle(h, &info) || GetFileType(h) != FILE_TYPE_DISK ||
      !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
      (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
    return false;

  PSID owner;
  PACL dacl;
  PSECURITY_DESCRIPTOR descriptor;
  if (GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                      &owner, NULL, &dacl, NULL, &descriptor) != ERROR_SUCCESS)
    return false;

  win_token_user user;
  PSID trusted_installer = NULL;
  bool ok = owner && IsValidSid(owner) && dacl && IsValidAcl(dacl) &&
            win_get_token_user(&user) &&
            ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464",
                                   &trusted_installer) &&
            win_sid_is_trusted(owner, user.user.User.Sid, trusted_installer);
  for (DWORD i = 0; ok && i < dacl->AceCount; ++i) {
    PVOID ace;
    ok = GetAce(dacl, i, &ace) && win_ace_is_safe(ace, user.user.User.Sid, trusted_installer);
  }
  if (trusted_installer) LocalFree(trusted_installer);
  LocalFree(descriptor);
  return ok;
}

int tod_platform_ensure_dir(const char *dir_path)
{
  wchar_t *path = utf8_to_wide(dir_path);
  if (!path) return -1;
  size_t len = wcslen(path);
  while (len > 1 && (path[len - 1] == L'\\' || path[len - 1] == L'/'))
    path[--len] = L'\0';

  HANDLE h = INVALID_HANDLE_VALUE;
  if (wcscmp(path, L".") == 0) {
    h = CreateFileW(path, READ_CONTROL | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL,
                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
  } else {
    HANDLE parent;
    wchar_t *child = win_validated_child(path, &parent);
    if (child) {
      SECURITY_ATTRIBUTES security;
      if (win_private_security(&security)) {
        h = win_open_child(parent, child, READ_CONTROL | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                           WIN_NT_OPEN_IF, true, &security, NULL);
        LocalFree(security.lpSecurityDescriptor);
      }
      CloseHandle(parent);
      free(child);
    }
  }
  free(path);
  if (h == INVALID_HANDLE_VALUE) return -1;
  bool ok = win_dir_is_private(h) && !win_handle_in_tmp(h);
  return CloseHandle(h) && ok ? 0 : -1;
}

static bool win_regular_file_info(HANDLE h, BY_HANDLE_FILE_INFORMATION *info)
{
  return GetFileInformationByHandle(h, info) && GetFileType(h) == FILE_TYPE_DISK &&
         !(info->dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

static HANDLE open_reserved_file(const tod_platform_reserved_file *rf, DWORD access)
{
  if (!win_parent_is_safe(rf->directory, rf->wide_path)) return INVALID_HANDLE_VALUE;
  HANDLE h = CreateFileW(rf->wide_path, access, WIN_FILE_SHARE, NULL, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT, NULL);
  if (h == INVALID_HANDLE_VALUE) return h;
  BY_HANDLE_FILE_INFORMATION info;
  if (win_regular_file_info(h, &info) &&
      info.dwVolumeSerialNumber == rf->id.dwVolumeSerialNumber &&
      info.nFileIndexHigh == rf->id.nFileIndexHigh &&
      info.nFileIndexLow == rf->id.nFileIndexLow)
    return h;
  CloseHandle(h);
  return INVALID_HANDLE_VALUE;
}

static bool win_delete_open_file(HANDLE h)
{
  FILE_DISPOSITION_INFO disposition = { .DeleteFile = TRUE };
  return SetFileInformationByHandle(h, FileDispositionInfo, &disposition, sizeof disposition);
}

static bool win_write_all(HANDLE h, const void *data, size_t len)
{
  const unsigned char *p = data;
  while (len) {
    DWORD chunk = len > 0xffffffffUL ? 0xffffffffUL : (DWORD)len;
    DWORD written = 0;
    if (!WriteFile(h, p, chunk, &written, NULL) || !written) return false;
    p += written;
    len -= written;
  }
  return true;
}

static bool win_publish_file(HANDLE h, const wchar_t *dest)
{
  size_t chars = wcslen(dest);
  if (chars > (MAXDWORD - sizeof(FILE_RENAME_INFO)) / sizeof *dest) return false;
  DWORD bytes = (DWORD)(chars * sizeof *dest);
  DWORD info_size = (DWORD)sizeof(FILE_RENAME_INFO) + bytes;
  FILE_RENAME_INFO *info = calloc(1, info_size);
  if (!info) return false;
  info->ReplaceIfExists = TRUE;
  info->RootDirectory = NULL;
  info->FileNameLength = bytes;
  wmemcpy(info->FileName, dest, chars + 1);
  bool ok = SetFileInformationByHandle(h, FileRenameInfo, info, info_size);
  free(info);
  return ok;
}

static int win_write_atomic(const wchar_t *dest, HANDLE parent, const void *data, size_t len,
                            tod_platform_reserved_file *rf)
{
  if (!win_parent_is_safe(parent, dest)) return -1;
  size_t dir_len = (size_t)(wcsrchr(dest, L'\\') - dest) + 1;
  if (dir_len > SIZE_MAX / sizeof(wchar_t) - 64) return -1;
  SECURITY_ATTRIBUTES attributes;
  if (!win_private_security(&attributes)) return -1;
  wchar_t *tmp = malloc((dir_len + 64) * sizeof *tmp);
  if (!tmp) {
    LocalFree(attributes.lpSecurityDescriptor);
    return -1;
  }
  wmemcpy(tmp, dest, dir_len);
  HANDLE h = INVALID_HANDLE_VALUE;
  for (unsigned int attempt = 0; attempt < 128; ++attempt) {
    if (swprintf(tmp + dir_len, 64, L".todtmp.%lu.%lu.tmp",
                 (unsigned long)GetCurrentProcessId(),
                 (unsigned long)InterlockedIncrement(&temp_counter)) < 0)
      break;
    h = CreateFileW(tmp, GENERIC_WRITE | FILE_READ_ATTRIBUTES | DELETE,
                    0, &attributes, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h != INVALID_HANDLE_VALUE) break;
    DWORD error = GetLastError();
    if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) break;
  }
  LocalFree(attributes.lpSecurityDescriptor);
  int rc = -1;
  if (h != INVALID_HANDLE_VALUE) {
    wchar_t *staged = win_final_path(h);
    BY_HANDLE_FILE_INFORMATION id;
    bool ok = staged && wcscmp(staged, tmp) == 0 &&
              win_parent_is_safe(parent, dest) && win_regular_file_info(h, &id) &&
              win_write_all(h, data, len) && FlushFileBuffers(h);
    free(staged);
    if (ok && rf) {
      HANDLE current = open_reserved_file(rf, FILE_READ_ATTRIBUTES);
      /* Classic Windows replacement requires closing the target handle. */
      ok = current != INVALID_HANDLE_VALUE && CloseHandle(current);
    }
    if (ok && win_parent_is_safe(parent, dest) && win_publish_file(h, dest)) {
      if (rf) rf->id = id;
      rc = 0;
    } else {
      win_delete_open_file(h);
    }
    if (!CloseHandle(h)) rc = -1;
  }
  free(tmp);
  return rc;
}

int tod_platform_write_atomic(const char *path, const void *data, size_t len)
{
  if (!data && len) return -1;
  wchar_t *w = utf8_to_wide(path);
  if (!w) return -1;
  HANDLE parent;
  wchar_t *child = win_validated_child(w, &parent);
  free(w);
  if (!child) return -1;
  wchar_t *dir = win_final_path(parent);
  wchar_t *dest = dir ? win_join_child(dir, child) : NULL;
  int rc = dest ? win_write_atomic(dest, parent, data, len, NULL) : -1;
  CloseHandle(parent);
  free(dest);
  free(dir);
  free(child);
  return rc;
}

tod_platform_reserved_file *tod_platform_reserve_temp(const char *const *dirs,
                                                      size_t dir_count,
                                                      const char *prefix)
{
  if (!dirs || !dir_count || !prefix) return NULL;
  size_t plen = strlen(prefix);
  if (!plen || plen > 32 || strcmp(prefix, ".") == 0 || strcmp(prefix, "..") == 0 ||
      strspn(prefix, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") != plen)
    return NULL;
  tod_platform_reserved_file *rf = calloc(1, sizeof *rf);
  if (!rf) return NULL;
  SECURITY_ATTRIBUTES attributes;
  if (!win_private_security(&attributes)) {
    free(rf);
    return NULL;
  }
  for (size_t i = 0; i < dir_count; ++i) {
    const char *dir = dirs[i];
    if (!dir || !*dir) continue;
    size_t dlen = strlen(dir);
    if (dlen > SIZE_MAX - plen - 64) continue;
    rf->path = malloc(dlen + plen + 64);
    if (!rf->path) break;
    for (unsigned int attempt = 0; attempt < 128; ++attempt) {
      int path_len = snprintf(rf->path, dlen + plen + 64, "%s%s%s-%lu-%lu.d", dir,
                              dir[dlen - 1] == '/' || dir[dlen - 1] == '\\' ? "" : "/", prefix,
                              (unsigned long)GetCurrentProcessId(),
                              (unsigned long)InterlockedIncrement(&temp_counter));
      if (path_len < 0 || (size_t)path_len > dlen + plen + 64 - sizeof "/data") break;
      wchar_t *w = utf8_to_wide(rf->path);
      if (!w) break;
      HANDLE parent;
      wchar_t *private_dir = win_validated_child(w, &parent);
      free(w);
      if (!private_dir) break;
      LONG status;
      /* Create and acquire the directory handle in one operation. */
      HANDLE directory = win_open_child(parent, private_dir, FILE_LIST_DIRECTORY | DELETE,
                                        FILE_SHARE_READ, WIN_NT_CREATE, true, &attributes, &status);
      free(private_dir);
      CloseHandle(parent);
      if (directory == INVALID_HANDLE_VALUE) {
        if (status == WIN_NT_NAME_COLLISION) continue;
        break;
      }

      /* Keep the FILE_SHARE_READ-only handle through cleanup. It protects the
       * directory from replacement, and the private ACL prevents other users
       * from creating, renaming or deleting entries while we hold it. */
      wchar_t *resolved = win_final_path(directory);
      if (!win_resolved_in_tmp(resolved))
        rf->wide_path = win_join_child(resolved, reserved_name);
      free(resolved);
      HANDLE h = INVALID_HANDLE_VALUE;
      if (rf->wide_path && win_parent_is_safe(directory, rf->wide_path))
        h = CreateFileW(rf->wide_path, FILE_READ_ATTRIBUTES | DELETE, WIN_FILE_SHARE,
                        &attributes, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
      bool ok = false;
      if (h != INVALID_HANDLE_VALUE) {
        ok = win_regular_file_info(h, &rf->id);
        if (!ok) win_delete_open_file(h);
        ok = CloseHandle(h) && ok;
      }
      if (ok) {
        rf->directory = directory;
        memcpy(rf->path + path_len, "/data", sizeof "/data");
        LocalFree(attributes.lpSecurityDescriptor);
        return rf;
      }
      win_delete_open_file(directory);
      CloseHandle(directory);
      free(rf->wide_path);
      rf->wide_path = NULL;
      break;
    }
    free(rf->path);
    rf->path = NULL;
  }
  LocalFree(attributes.lpSecurityDescriptor);
  free(rf);
  return NULL;
}

const char *tod_platform_reserved_path(const tod_platform_reserved_file *rf)
{
  return rf ? rf->path : NULL;
}

int tod_platform_reserved_write(tod_platform_reserved_file *rf, const void *data, size_t len)
{
  if (!rf || (!data && len)) return -1;
  return win_write_atomic(rf->wide_path, rf->directory, data, len, rf);
}

int tod_platform_reserved_read(tod_platform_reserved_file *rf, size_t max_bytes,
                               uint8_t **out_data, size_t *out_len)
{
  if (out_data) *out_data = NULL;
  if (out_len) *out_len = 0;
  if (!rf || !out_data || !out_len || !max_bytes) return -1;
  HANDLE h = open_reserved_file(rf, GENERIC_READ);
  if (h == INVALID_HANDLE_VALUE) return -1;
  LARGE_INTEGER size;
  if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 ||
      (uint64_t)size.QuadPart > max_bytes) {
    CloseHandle(h);
    return -1;
  }
  size_t len = (size_t)size.QuadPart;
  uint8_t *data = malloc(len ? len : 1);
  if (!data) {
    CloseHandle(h);
    return -1;
  }
  size_t pos = 0;
  while (pos < len) {
    DWORD chunk = len - pos > 0xffffffffUL ? 0xffffffffUL : (DWORD)(len - pos);
    DWORD got = 0;
    if (!ReadFile(h, data + pos, chunk, &got, NULL) || !got) break;
    pos += got;
  }
  if (!CloseHandle(h) || pos != len) {
    free(data);
    return -1;
  }
  *out_data = data;
  *out_len = len;
  return 0;
}

int tod_platform_reserved_cleanup(tod_platform_reserved_file *rf)
{
  if (!rf) return 0;
  int rc = -1;
  HANDLE h = open_reserved_file(rf, DELETE | FILE_READ_ATTRIBUTES);
  if (h != INVALID_HANDLE_VALUE) {
    bool deleted = win_delete_open_file(h);
    if (CloseHandle(h) && deleted) rc = 0;
  }
  if (!win_delete_open_file(rf->directory)) rc = -1;
  if (!CloseHandle(rf->directory)) rc = -1;
  free(rf->wide_path);
  free(rf->path);
  free(rf);
  return rc;
}

tod_platform_lock *tod_platform_lock_acquire(const char *lock_path)
{
  wchar_t *w = utf8_to_wide(lock_path);
  if (!w) return NULL;
  HANDLE parent;
  wchar_t *child = win_validated_child(w, &parent);
  free(w);
  if (!child) return NULL;
  HANDLE h = win_open_child(parent, child, GENERIC_READ | GENERIC_WRITE, 0,
                            WIN_NT_OPEN_IF, false, NULL, NULL);
  CloseHandle(parent);
  free(child);
  if (h == INVALID_HANDLE_VALUE) return NULL;
  BY_HANDLE_FILE_INFORMATION info;
  if (!win_regular_file_info(h, &info) || win_handle_in_tmp(h)) { CloseHandle(h); return NULL; }
  tod_platform_lock *lock = malloc(sizeof *lock);
  if (!lock) { CloseHandle(h); return NULL; }
  lock->handle = h;
  return lock;
}

void tod_platform_lock_release(tod_platform_lock *lock)
{
  if (!lock) return;
  CloseHandle(lock->handle);
  free(lock);
}
#endif

#endif /* !__linux__ */
