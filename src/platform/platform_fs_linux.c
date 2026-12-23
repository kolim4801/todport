/* SPDX-License-Identifier: GPL-3.0-or-later */

#ifdef __linux__
#define _GNU_SOURCE

#include "platform/platform.h"

#include "core/sha256.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <linux/magic.h>
#include <sys/vfs.h>
#include <unistd.h>

#if defined(TOD_HAVE_GETRANDOM)
#include <sys/random.h>
#endif

#ifndef O_PATH
#error "Configure requires Linux O_PATH"
#endif

static bool is_virtual_pseudo_fs(unsigned long ftype)
{
  switch (ftype) {
  case PROC_SUPER_MAGIC:
  case SYSFS_MAGIC:
  case DEBUGFS_MAGIC:
  case TRACEFS_MAGIC:
  case SECURITYFS_MAGIC:
  case SELINUX_MAGIC:
  case SMACK_MAGIC:
  case CGROUP_SUPER_MAGIC:
  case CGROUP2_SUPER_MAGIC:
  case PSTOREFS_MAGIC:
  case EFIVARFS_MAGIC:
  case XENFS_SUPER_MAGIC:
  case OPENPROM_SUPER_MAGIC:
  case BINFMTFS_MAGIC:
  case DEVPTS_SUPER_MAGIC:
  case FUTEXFS_SUPER_MAGIC:
  case PIPEFS_MAGIC:
  case SOCKFS_MAGIC:
  case USBDEVICE_SUPER_MAGIC:
  case ANON_INODE_FS_MAGIC:
  case BDEVFS_MAGIC:
  case MTD_INODE_FS_MAGIC:
  case 0x62656570UL: /* configfs */
  case 0x65735543UL: /* fusectl */
#ifdef RDTGROUP_SUPER_MAGIC
  case RDTGROUP_SUPER_MAGIC:
#endif
#ifdef BINDERFS_SUPER_MAGIC
  case BINDERFS_SUPER_MAGIC:
#endif
#ifdef NSFS_MAGIC
  case NSFS_MAGIC:
#endif
#ifdef BPF_FS_MAGIC
  case BPF_FS_MAGIC:
#endif
#ifdef DMA_BUF_MAGIC
  case DMA_BUF_MAGIC:
#endif
#ifdef DEVMEM_MAGIC
  case DEVMEM_MAGIC:
#endif
#ifdef SECRETMEM_MAGIC
  case SECRETMEM_MAGIC:
#endif
#ifdef PID_FS_MAGIC
  case PID_FS_MAGIC:
#endif
    return true;
  default:
    return false;
  }
}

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

  struct stat pre, st;
  int pfd, fd = -1;
  FILE *fp;

  do {
    pfd = open(path, O_PATH | O_CLOEXEC);
  } while (pfd < 0 && errno == EINTR);
  if (pfd < 0)
    return TOD_PLATFORM_OPEN_IO;
  if (fstat(pfd, &pre) < 0) {
    int err = errno;
    close(pfd);
    errno = err;
    return TOD_PLATFORM_OPEN_IO;
  }
  if (!S_ISREG(pre.st_mode)) {
    close(pfd);
    return TOD_PLATFORM_OPEN_NOT_REGULAR;
  }
  struct statfs fs;
  if (fstatfs(pfd, &fs) < 0) {
    int err = errno;
    close(pfd);
    errno = err;
    return TOD_PLATFORM_OPEN_IO;
  }
  if (is_virtual_pseudo_fs((unsigned long)fs.f_type)) {
    close(pfd);
    return TOD_PLATFORM_OPEN_NOT_REGULAR;
  }

  char proc_path[64];
  snprintf(proc_path, sizeof(proc_path), "/proc/self/fd/%d", pfd);
  do {
    fd = open(proc_path, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
  } while (fd < 0 && errno == EINTR);
  if (fd < 0) {
    int open_err = errno;
    close(pfd);
    errno = open_err;
    return TOD_PLATFORM_OPEN_IO;
  }

  if (fstat(fd, &st) < 0)
    goto io_error;
  if (!S_ISREG(st.st_mode)) {
    close(fd);
    close(pfd);
    return TOD_PLATFORM_OPEN_NOT_REGULAR;
  }
  if (st.st_size < 0 || st.st_dev != pre.st_dev || st.st_ino != pre.st_ino)
    goto io_error;
  close(pfd);
  pfd = -1;

  fp = fdopen(fd, "rb");
  if (!fp)
    goto io_error;
  *out_fp = fp;
  if (out_size)
    *out_size = (uint64_t)st.st_size;
  return TOD_PLATFORM_OPEN_OK;

io_error:
  {
    int saved_err = errno;
    close(fd);
    if (pfd >= 0)
      close(pfd);
    errno = saved_err;
  }
  return TOD_PLATFORM_OPEN_IO;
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

#if defined(TOD_HAVE_GETRANDOM)
  unsigned char *dst = out;
  size_t done = 0;
  while (done < len) {
    ssize_t n = getrandom(dst + done, len - done, 0);
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0) {
      memset(out, 0, len);
      return false;
    }
    done += (size_t)n;
  }
  return true;
#elif defined(TOD_HAVE_ARC4RANDOM_BUF)
  arc4random_buf(out, len);
  return true;
#else
#error "Configure requires getrandom or arc4random_buf"
#endif
}

static bool dirfd_in_tmp(int dirfd)
{
  struct stat st, tmp_st;
  if (fstat(dirfd, &st) != 0 || stat("/tmp", &tmp_st) != 0)
    return true;
  if (st.st_dev == tmp_st.st_dev && st.st_ino == tmp_st.st_ino)
    return true;

  char proc_fd[64];
  int len = snprintf(proc_fd, sizeof proc_fd, "/proc/self/fd/%d", dirfd);
  if (len < 0 || (size_t)len >= sizeof proc_fd)
    return true;

  char resolved[4096];
  ssize_t n = readlink(proc_fd, resolved, sizeof resolved);
  if (n > 0 && (size_t)n < sizeof resolved) {
    resolved[n] = '\0';
    return strcmp(resolved, "/tmp") == 0 || strncmp(resolved, "/tmp/", 5) == 0;
  }

  int cur = dirfd;
  struct stat cur_st = st;
  for (int depth = 0; depth < 256; ++depth) {
    int parent = openat(cur, "..", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (cur != dirfd)
      close(cur);
    if (parent < 0)
      return true;

    struct stat parent_st;
    if (fstat(parent, &parent_st) != 0 ||
        (parent_st.st_dev == tmp_st.st_dev && parent_st.st_ino == tmp_st.st_ino)) {
      close(parent);
      return true;
    }
    if (parent_st.st_dev == cur_st.st_dev && parent_st.st_ino == cur_st.st_ino) {
      close(parent);
      return false;
    }
    cur = parent;
    cur_st = parent_st;
  }
  close(cur);
  return true;
}

bool tod_platform_dir_in_tmp(const char *dir_path)
{
  if (!dir_path || !*dir_path)
    return true;
  int fd = open(dir_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0)
    return true;
  bool in_tmp = dirfd_in_tmp(fd);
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
      in_tmp = strcmp(resolved, "/tmp") == 0 || strncmp(resolved, "/tmp/", 5) == 0;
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

static int open_validated_parent_dir(const char *path, int *out_dirfd, char base_out[200])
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
  int dirfd = open(dir ? dir : ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  free(dir);
  if (dirfd < 0)
    return -1;
  if (dirfd_in_tmp(dirfd)) {
    close(dirfd);
    return -1;
  }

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
  if (open_validated_parent_dir(path, &parent_fd, base) != 0)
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
               st.st_uid == geteuid() && !dirfd_in_tmp(dfd);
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

int tod_platform_write_atomic(const char *path, const void *data, size_t len)
{
  int dirfd;
  char base[200];
  if ((!data && len > 0) || open_validated_parent_dir(path, &dirfd, base) != 0)
    return -1;

  int result = -1;
  char tmp[] = ".todtmp.0000000000000000";
  if (!random_hex(tmp + 8) || strcmp(tmp, base) == 0)
    goto close_dir;

  int fd = openat(dirfd, tmp,
                  O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (fd < 0)
    goto close_dir;

  bool synced = write_all_fd(fd, data, len) == 0 && fsync(fd) == 0;
  int closed = close(fd);
  if (!synced || closed != 0 || renameat(dirfd, tmp, dirfd, base) != 0) {
    unlinkat(dirfd, tmp, 0);
    goto close_dir;
  }
  if (fsync(dirfd) == 0)
    result = 0;

close_dir:
  if (close(dirfd) != 0)
    return -1;
  return result;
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

static bool reserved_subdir_matches(const tod_platform_reserved_file *rf)
{
  struct stat st;
  return fstatat(rf->parent_fd, rf->subdir, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
         S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 0077) == 0 &&
         st.st_dev == rf->subdir_dev && st.st_ino == rf->subdir_ino;
}

static bool storage_fd(int fd)
{
  struct statfs fs;
  return fstatfs(fd, &fs) == 0 && !is_virtual_pseudo_fs((unsigned long)fs.f_type);
}

struct tod_platform_lock {
  int fd;
};

tod_platform_lock *tod_platform_lock_acquire(const char *lock_path)
{
  int dirfd;
  char base[200];
  if (open_validated_parent_dir(lock_path, &dirfd, base) != 0)
    return NULL;

  int fd = openat(dirfd, base, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
  close(dirfd);
  if (fd < 0)
    return NULL;

  struct stat st;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
      st.st_uid != geteuid() || !storage_fd(fd)) {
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
    if (S_ISREG(st.st_mode) && st.st_uid == geteuid() && storage_fd(fd)) {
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
    if (dirfd_in_tmp(rf->parent_fd)) {
      close(rf->parent_fd);
      continue;
    }

    for (int attempt = 0; attempt < 4; ++attempt) {
      char suffix[17];
      if (!random_hex(suffix))
        break;
      snprintf(rf->subdir, sizeof rf->subdir, "%.32s_%s", prefix, suffix);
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
            (dst.st_mode & 0077) == 0 && !dirfd_in_tmp(rf->dirfd) &&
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
      rst.st_size < 0 || (uint64_t)rst.st_size > max_bytes || !storage_fd(rfd)) {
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

#endif
