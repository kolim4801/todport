/* SPDX-License-Identifier: GPL-3.0-or-later */
#if !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif
#define TODSETUP_INTERNAL
#include "todsetup.h"
#include "../src/core/sha256.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <stdatomic.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

enum { PATH_CAP = TODSETUP_PATH_CAP };

static const char *const lot_dirs[] = {"", "LotFiles", "app/LotFiles"};
static char stored_argv0[PATH_CAP];

void todsetup_set_argv0(const char *argv0)
{
  size_t len = argv0 ? strlen(argv0) : 0;
  if (len >= sizeof stored_argv0) len = 0;
  if (len) memmove(stored_argv0, argv0, len);
  stored_argv0[len] = '\0';
}

#ifndef _WIN32
static int resolve_argv0(char *out, size_t cap)
{
  char candidate[PATH_CAP];
  char *resolved = NULL;
  if (!*stored_argv0) return -1;
  if (strchr(stored_argv0, '/')) {
    resolved = realpath(stored_argv0, NULL);
  } else {
    const char *path = getenv("PATH");
    if (!path) return -1;
    do {
      size_t len = strcspn(path, ":");
      int n = len >= sizeof candidate ? -1 : len ? snprintf(candidate, sizeof candidate, "%.*s/%s",
                             (int)len, path, stored_argv0)
                  : snprintf(candidate, sizeof candidate, "./%s", stored_argv0);
      if (n >= 0 && (size_t)n < sizeof candidate && access(candidate, X_OK) == 0) {
        struct stat st;
        if (stat(candidate, &st) == 0 && S_ISREG(st.st_mode))
          resolved = realpath(candidate, NULL);
        if (resolved) break;
      }
      path += len;
      if (!*path) break;
      ++path;
    } while (1);
  }
  if (!resolved) return -1;
  int n = snprintf(out, cap, "%s", resolved);
  free(resolved);
  return n < 0 || (size_t)n >= cap ? -1 : 0;
}
#endif

static bool join_path(char *out, size_t cap, const char *dir, const char *name)
{
  size_t len = strlen(dir);
  if (!len)
    return false;
  const char *sep = !*name || dir[len - 1] == '/' ? "" : "/";
  int n = snprintf(out, cap, "%s%s%s", dir, sep, name);
  return n >= 0 && (size_t)n < cap;
}

int todsetup_join(char *out, size_t cap, const char *dir, const char *name)
{
  return join_path(out, cap, dir, name) ? 0 : -1;
}

void todsetup_parent(char *path)
{
  char *slash = strrchr(path, '/');
  if (!slash) strcpy(path, ".");
#ifdef _WIN32
  else if (slash == path + 2 && path[1] == ':') slash[1] = '\0';
#endif
  else if (slash == path) slash[1] = '\0';
  else *slash = '\0';
}

int todsetup_default_package_dir(char *out, size_t cap)
{
  char exe[PATH_CAP] = {0};
  if (!out || !cap) return -1;
#if defined(__linux__)
  ssize_t len = readlink("/proc/self/exe", exe, sizeof exe);
  if (len > 0 && (size_t)len < sizeof exe) exe[len] = '\0';
  else exe[0] = '\0';
#elif defined(__APPLE__)
  char path[PATH_CAP];
  uint32_t len = sizeof path;
  if (_NSGetExecutablePath(path, &len) == 0 && !realpath(path, exe)) exe[0] = '\0';
#elif defined(_WIN32)
  DWORD len = GetModuleFileNameA(NULL, exe, sizeof exe);
  if (!len || len >= sizeof exe) return -1;
  for (char *p = exe; *p; ++p)
    if (*p == '\\') *p = '/';
#endif
#ifndef _WIN32
  if (!exe[0] && resolve_argv0(exe, sizeof exe) != 0) return -1;
#endif
  todsetup_parent(exe);
  todsetup_parent(exe);
  int n = snprintf(out, cap, "%s", exe);
  return n < 0 || (size_t)n >= cap ? -1 : 0;
}

static int copy_contents(FILE *in, FILE *out)
{
  unsigned char buffer[65536];
  size_t n;
  while ((n = fread(buffer, 1, sizeof buffer, in)) != 0)
    if (fwrite(buffer, 1, n, out) != n) return -1;
  return ferror(in) ? -1 : 0;
}

static char *resolve_path(const char *path)
{
#ifdef _WIN32
  char *full = _fullpath(NULL, path, PATH_CAP);
  for (char *p = full; p && *p; ++p)
    if (*p == '\\') *p = '/';
  return full;
#else
  return realpath(path, NULL);
#endif
}

static char *resolve_destination(const char *path)
{
#ifdef _WIN32
  return resolve_path(path);
#else
  char prefix[PATH_CAP], *parent;
  size_t len = strlen(path);
  if (!len || len >= sizeof prefix) {
    errno = len ? ENAMETOOLONG : ENOENT;
    return NULL;
  }
  strcpy(prefix, path);
  /* A fresh install can have multiple missing destination components. */
  while (!(parent = resolve_path(len ? prefix : "."))) {
    if (errno != ENOENT || !len || (len == 1 && prefix[0] == '/'))
      return NULL;
    char *slash = strrchr(prefix, '/');
    len = slash ? (size_t)(slash - prefix) : 0;
    if (slash == prefix) len = 1;
    prefix[len] = '\0';
  }
  size_t parent_len = strlen(parent);
  if (!path[len]) return parent;
  if (parent_len >= sizeof prefix) {
    free(parent);
    errno = ENAMETOOLONG;
    return NULL;
  }
  strcpy(prefix, parent);
  free(parent);
  const char *next = path + len;
  while (*next) {
    next += strspn(next, "/");
    size_t count = strcspn(next, "/");
    if (!count) break;
    /* Reject paths that would need to create a directory before leaving it. */
    if (count == 2 && !strncmp(next, "..", count)) {
      errno = ENOENT;
      return NULL;
    }
    if (count != 1 || *next != '.') {
      if (parent_len + count + 1 >= sizeof prefix) {
        errno = ENAMETOOLONG;
        return NULL;
      }
      if (prefix[parent_len - 1] != '/') prefix[parent_len++] = '/';
      memcpy(prefix + parent_len, next, count);
      parent_len += count;
    }
    next += count;
  }
  prefix[parent_len] = '\0';
  return strdup(prefix);
#endif
}

int todsetup_normalize_path(const char *path, char *out, size_t cap)
{
  char expanded[PATH_CAP];
  char *resolved;
  int n;
  if (!path || !*path) { errno = ENOENT; return -1; }
  if (path[0] == '~' && path[1] == '/') {
    const char *home = getenv("HOME");
    if (!home || !*home) { errno = ENOENT; return -1; }
    n = snprintf(expanded, sizeof expanded, "%s/%s", home, path + 2);
    if (n < 0 || (size_t)n >= sizeof expanded) { errno = ENAMETOOLONG; return -1; }
    path = expanded;
  }
  resolved = resolve_destination(path);
  if (!resolved) return -1;
  n = snprintf(out, cap, "%s", resolved);
  free(resolved);
  if (n < 0 || (size_t)n >= cap) { errno = ENAMETOOLONG; return -1; }
  return 0;
}

static bool path_contains(const char *parent, const char *path)
{
  size_t len = strlen(parent);
#ifdef _WIN32
  if (_strnicmp(parent, path, len) != 0) return false;
#else
  if (strncmp(parent, path, len) != 0) return false;
#endif
  return parent[len - 1] == '/' || path[len] == '/' || path[len] == '\0';
}

int todsetup_check_disjoint(const char *src, const char *dst)
{
  char *source = resolve_path(src);
  if (!source) return -1;
  char *dest = resolve_destination(dst);
  if (!dest) {
    int saved = errno;
    free(source);
    errno = saved;
    return -1;
  }
  bool overlap = path_contains(source, dest) || path_contains(dest, source);
  free(dest);
  free(source);
  if (!overlap) return 0;
  errno = EINVAL;
  return -1;
}

#ifdef _WIN32
static int destination_path(const char *path, struct stat *st, bool create)
{
  char copy[PATH_CAP];
  size_t len = path ? strlen(path) : 0;
  if (!len || len >= sizeof copy) {
    errno = len ? ENAMETOOLONG : EINVAL;
    return -1;
  }
  strcpy(copy, path);
  for (char *p = copy + 1; ; ++p) {
    bool final = *p == '\0';
    if (!final && (*p != '/' || p[-1] == '/')) continue;
    if (!final) *p = '\0';
    /* The drive prefix is part of the root, never a directory to create. */
    if (!final && p == copy + 2 && copy[1] == ':') {
      *p = '/';
      continue;
    }
    int status = stat(copy, st);
    if (status != 0) {
      if (errno != ENOENT) return -1;
      if (!create) return 0;
      if (_mkdir(copy) != 0 && errno != EEXIST) return -1;
      if (stat(copy, st) != 0) return -1;
    }
    if ((!final || create) && !S_ISDIR(st->st_mode)) {
      errno = ENOTDIR;
      return -1;
    }
    if (final) return 1;
    *p = '/';
  }
}
#else
static bool valid_component(const char *name)
{
  if (name && *name && !strchr(name, '/') && strcmp(name, ".") && strcmp(name, ".."))
    return true;
  errno = EINVAL;
  return false;
}

int todsetup_open_subdir(int dirfd, const char *name, bool create)
{
  if (!valid_component(name)) return -1;
  const int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_DIRECTORY;
  int fd = openat(dirfd, name, flags);
  if (fd < 0 && create && errno == ENOENT) {
    if (mkdirat(dirfd, name, 0755) != 0 && errno != EEXIST) return -1;
    fd = openat(dirfd, name, flags);
  }
  return fd;
}

int todsetup_open_dir(const char *path, bool create)
{
  char copy[PATH_CAP];
  size_t len = path ? strlen(path) : 0;
  if (!len || len >= sizeof copy) {
    errno = len ? ENAMETOOLONG : EINVAL;
    return -1;
  }
  memcpy(copy, path, len + 1);
  int fd = open(copy[0] == '/' ? "/" : ".", O_RDONLY | O_CLOEXEC | O_DIRECTORY);
  if (fd < 0) return -1;

  char *save;
  for (char *name = strtok_r(copy, "/", &save); name; name = strtok_r(NULL, "/", &save)) {
    /* Explicit full paths may traverse dot components. Single-name helpers
     * only accept entries directly below their directory descriptor. */
    int next;
    if (!strcmp(name, ".") || !strcmp(name, ".."))
      next = openat(fd, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_DIRECTORY);
    else
      next = todsetup_open_subdir(fd, name, create);
    int saved = errno;
    close(fd);
    if (next < 0) {
      errno = saved;
      return -1;
    }
    fd = next;
  }
  return fd;
}

int todsetup_open_parent(const char *path, const char **name)
{
  char parent[PATH_CAP];
  size_t len = path ? strlen(path) : 0;
  if (!name || !len || len >= sizeof parent) {
    errno = len >= sizeof parent ? ENAMETOOLONG : EINVAL;
    return -1;
  }
  const char *slash = strrchr(path, '/');
  *name = slash ? slash + 1 : path;
  if (!valid_component(*name)) return -1;
  memcpy(parent, path, len + 1);
  todsetup_parent(parent);
  return todsetup_open_dir(parent, false);
}

int todsetup_stat_at(int dirfd, const char *name, struct stat *st)
{
  if (!valid_component(name)) return -1;
  if (fstatat(dirfd, name, st, AT_SYMLINK_NOFOLLOW) != 0)
    return errno == ENOENT ? 0 : -1;
  if (S_ISLNK(st->st_mode)) {
    errno = ELOOP;
    return -1;
  }
  return 1;
}

FILE *todsetup_open_part(int dirfd, const char *name, char part[PATH_CAP])
{
  static atomic_uint counter;
  struct stat st;
  if (todsetup_stat_at(dirfd, name, &st) < 0) return NULL;

  int fd;
  for (;;) {
    unsigned serial = atomic_fetch_add_explicit(&counter, 1, memory_order_relaxed);
    int n = snprintf(part, PATH_CAP, ".todsetup-%ld-%u.part", (long)getpid(), serial);
    if (n < 0 || n >= PATH_CAP) {
      errno = ENAMETOOLONG;
      return NULL;
    }
    if (!strcmp(part, name)) continue;
    fd = openat(dirfd, part, O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd >= 0) break;
    if (errno != EEXIST) return NULL;
  }

  FILE *stream = fdopen(fd, "wb");
  if (!stream) {
    int saved = errno;
    close(fd);
    unlinkat(dirfd, part, 0);
    errno = saved;
  }
  return stream;
}

int todsetup_finish_part(int dirfd, const char *name, const char *part,
                         FILE *stream, mode_t mode, int result)
{
  struct stat st;
  if (result == 0 && (fflush(stream) != 0 || fchmod(fileno(stream), mode) != 0))
    result = -1;
  if (fclose(stream) != 0) result = -1;
  if (result == 0) {
    if (todsetup_stat_at(dirfd, name, &st) >= 0 && renameat(dirfd, part, dirfd, name) == 0)
      return 0;
    result = -1;
  }
  int saved = errno;
  if (unlinkat(dirfd, part, 0) != 0) return -1;
  errno = saved;
  return result;
}

int todsetup_copy_at(const char *src, int dirfd, const char *name, bool executable)
{
  char part[PATH_CAP];
  struct stat st;
  if (!src) {
    errno = EINVAL;
    return -1;
  }
  int fd = open(src, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0) return -1;
  if (fstat(fd, &st) != 0) {
    int saved = errno;
    close(fd);
    errno = saved;
    return -1;
  }
  if (!S_ISREG(st.st_mode)) {
    close(fd);
    errno = EINVAL;
    return -1;
  }
  FILE *in = fdopen(fd, "rb");
  if (!in) {
    int saved = errno;
    close(fd);
    errno = saved;
    return -1;
  }
  FILE *out = todsetup_open_part(dirfd, name, part);
  int result = out ? copy_contents(in, out) : -1;
  if (fclose(in) != 0) result = -1;
  return out ? todsetup_finish_part(dirfd, name, part, out, executable ? 0755 : 0644, result)
             : result;
}
#endif

int todsetup_mkdirs(const char *path)
{
#ifdef _WIN32
  struct stat st;
  return destination_path(path, &st, true) < 0 ? -1 : 0;
#else
  int fd = todsetup_open_dir(path, true);
  return fd < 0 ? -1 : close(fd);
#endif
}

static int copy_file(const char *src, const char *dst, bool executable)
{
  if (!src || !dst) return -1;
#ifdef _WIN32
  (void)executable;
  FILE *in = fopen(src, "rb");
  if (!in) return -1;
  FILE *out = fopen(dst, "wb");
  int result = out && copy_contents(in, out) == 0 && fflush(out) == 0 ? 0 : -1;
  if (out && fclose(out) != 0) result = -1;
  if (fclose(in) != 0) result = -1;
#else
  const char *name;
  int fd = todsetup_open_parent(dst, &name);
  if (fd < 0) return -1;
  int result = todsetup_copy_at(src, fd, name, executable);
  int saved = errno;
  close(fd);
  errno = saved;
#endif
  return result;
}

int todsetup_copy_file(const char *src, const char *dst)
{
  return copy_file(src, dst, false);
}

#ifndef _WIN32
int todsetup_copy_executable(const char *src, const char *dst)
{
  return copy_file(src, dst, true);
}
#endif

static bool find_lot_dir(const char *root, const char *name, char dir[PATH_CAP])
{
  char path[PATH_CAP];
  struct stat st;
  for (size_t i = 0; i < sizeof lot_dirs / sizeof lot_dirs[0]; ++i) {
    if (join_path(dir, PATH_CAP, root, lot_dirs[i]) &&
        join_path(path, sizeof path, dir, name) && stat(path, &st) == 0 &&
        S_ISREG(st.st_mode))
      return true;
  }
  return false;
}

static void add_candidate(const char *candidate, char (*out)[1024], int *count)
{
  if (!candidate || !*candidate)
    return;
  char dir[PATH_CAP];
  char *path = realpath(candidate, NULL);
  if (path && strlen(path) < sizeof out[0] &&
      (find_lot_dir(path, "World.lot", dir) ||
       (find_lot_dir(path, "Base.lot", dir) &&
        find_lot_dir(path, "LoadSequence.lot", dir)))) {
    int i = 0;
    while (i < *count && strcmp(out[i], path) != 0)
      ++i;
    if (i == *count) {
      strcpy(out[i], path);
      ++*count;
    }
  }
  free(path);
}

int todsetup_find_game(char (*out)[1024], int max)
{
  if (!out || max <= 0)
    return 0;
  const char *const candidates[] = {
    getenv("TODSETUP_GAMEDIR"), getenv("TOD_GAME_DIR"), "."
  };
  int count = 0;
  for (size_t i = 0; i < sizeof candidates / sizeof candidates[0] && count < max; ++i)
    add_candidate(candidates[i], out, &count);

  const char *home = getenv("HOME");
  const char *const home_paths[] = {
    "GOG Games/Throne of Darkness",
    ".wine/drive_c/GOG Games/Throne of Darkness",
    "Games/throne-of-darkness"
  };
  char path[PATH_CAP];
  for (size_t i = 0; home && i < sizeof home_paths / sizeof home_paths[0] && count < max; ++i) {
    if (join_path(path, sizeof path, home, home_paths[i]))
      add_candidate(path, out, &count);
  }
  return count;
}

/* Return 1 for a LOT entry, 0 for an unrelated line, and -1 for an invalid entry. */
static int parse_lot(char *line, size_t len, const char **name, uint8_t digest[32])
{
  static const char prefix[] = "  ./app/LotFiles/";
  while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
    line[--len] = '\0';
  if (line[0] == '#')
    return 0;
  char *path = strstr(line, prefix);
  if (!path)
    return 0;
  *name = path + sizeof prefix - 1;
  size_t name_len = strlen(*name);
  if (name_len < 4 || strcmp(*name + name_len - 4, ".lot") != 0)
    return 0;
  if (path - line != 64 || name_len == 4 || strchr(*name, '/') ||
      strlen(line) != len)
    return -1;
  *path = '\0';
  return tod_sha256_parse_hex(line, digest) ? 1 : -1;
}

static int hash_file(const char *source, const uint8_t expected[32],
#ifdef _WIN32
                     const char *dest)
#else
                     int dirfd, const char *name)
#endif
{
  char part[PATH_CAP];
  FILE *output = NULL;
  FILE *input = fopen(source, "rb");
  if (!input)
    return -1;

  int result = -1;
  uint8_t digest[32];
#ifdef _WIN32
  bool copy = dest != NULL;
#else
  bool copy = dirfd >= 0;
#endif
  if (!copy) {
    if (tod_sha256_stream(input, digest))
      result = tod_sha256_eq(digest, expected) ? 0 : 1;
  } else {
#ifdef _WIN32
    int n = snprintf(part, sizeof part, "%s.XXXXXX", dest);
    struct stat st;
    if (n >= 0 && (size_t)n < sizeof part &&
        destination_path(dest, &st, false) >= 0) {
      if (_mktemp_s(part, strlen(part) + 1) == 0) output = fopen(part, "wbx");
    }
#else
    output = todsetup_open_part(dirfd, name, part);
#endif
    if (output) {
      tod_sha256_ctx ctx;
      tod_sha256_init(&ctx);
      uint8_t buffer[64 * 1024];
      size_t bytes;
      while ((bytes = fread(buffer, 1, sizeof buffer, input)) != 0) {
        if (fwrite(buffer, 1, bytes, output) != bytes)
          break;
        tod_sha256_update(&ctx, buffer, bytes);
      }
      if (!bytes && !ferror(input)) {
        tod_sha256_final(&ctx, digest);
        result = tod_sha256_eq(digest, expected) ? 0 : 1;
      }
    }
  }

  if (fclose(input) != 0)
    result = -1;
  if (output) {
#ifdef _WIN32
    if (fclose(output) != 0)
      result = -1;
    struct stat st;
    if (result == 0 && (destination_path(dest, &st, false) < 0 ||
                        rename(part, dest) != 0))
      result = -1;
    if (result != 0 && remove(part) != 0)
      result = -1;
#else
    result = todsetup_finish_part(dirfd, name, part, output, 0644, result);
#endif
  }
  return result;
}

static int prepare_destination(char out[PATH_CAP], const char *dest, const char *source)
{
  if (!join_path(out, PATH_CAP, dest, "LotFiles"))
    return -1;

  struct stat target;
#ifdef _WIN32
  bool exists = stat(out, &target) == 0;
#else
  int fd = todsetup_open_dir(out, true);
  if (fd < 0) return -1;
  if (fstat(fd, &target) != 0) {
    int saved = errno;
    close(fd);
    errno = saved;
    return -1;
  }
  bool exists = true;
#endif
  if (exists) {
    char path[PATH_CAP];
    struct stat original;
    for (size_t i = 0; i < sizeof lot_dirs / sizeof lot_dirs[0]; ++i) {
      if (join_path(path, sizeof path, source, lot_dirs[i]) &&
          stat(path, &original) == 0 && original.st_dev == target.st_dev &&
          original.st_ino == target.st_ino) {
#ifndef _WIN32
        close(fd);
#endif
        errno = EINVAL;
        return -1;
      }
    }
  }
#ifdef _WIN32
  return todsetup_mkdirs(out);
#else
  return fd;
#endif
}

static int process_lots(const char *gamedir, const char *dest_game,
                        const char *manifest_path, todsetup_progress_fn cb, void *ud)
{
  if (!gamedir || !*gamedir || !manifest_path)
    return -1;
  FILE *manifest = fopen(manifest_path, "r");
  if (!manifest)
    return -1;

  char *line = NULL;
  size_t cap = 0, count = 0, done = 0;
  ssize_t len;
  const char *name;
  uint8_t digest[32];
  char source_dir[PATH_CAP], dest_dir[PATH_CAP];
  int dest_fd = -1;
  int result = -1;

  while ((len = getline(&line, &cap, manifest)) >= 0) {
    int entry = parse_lot(line, (size_t)len, &name, digest);
    if (entry < 0) {
      result = -1;
      goto finish;
    }
    if (entry > 0) {
      if (!count && !find_lot_dir(gamedir, name, source_dir))
        goto finish;
      ++count;
    }
  }
  if (!feof(manifest) || ferror(manifest) || !count || fseek(manifest, 0, SEEK_SET) != 0)
    goto finish;
  if (dest_game) {
    dest_fd = prepare_destination(dest_dir, dest_game, gamedir);
    if (dest_fd < 0) goto finish;
  }

  result = 0;

  while ((len = getline(&line, &cap, manifest)) >= 0) {
    int entry = parse_lot(line, (size_t)len, &name, digest);
    if (entry < 0) {
      result = -1;
      goto finish;
    }
    if (!entry)
      continue;
    char source[PATH_CAP];
    if (done == count || !join_path(source, sizeof source, source_dir, name)) {
      result = -1;
      goto finish;
    }
#ifdef _WIN32
    char dest[PATH_CAP];
    if (dest_game && !join_path(dest, sizeof dest, dest_dir, name)) {
      result = -1;
      goto finish;
    }
    int status = hash_file(source, digest, dest_game ? dest : NULL);
#else
    int status = hash_file(source, digest, dest_fd, name);
#endif
    if (status < 0) {
      result = -1;
      goto finish;
    }
    ++done;
    if (status == 1) {
      result = 1;
      if (cb) cb(ud, name, -1.0);
      if (dest_game) goto finish;
      continue;
    }
    if (cb)
      cb(ud, name, (double)done / (double)count);
  }
  if (!feof(manifest) || ferror(manifest) || done != count)
    result = -1;

finish:
#ifndef _WIN32
  if (dest_fd >= 0) close(dest_fd);
#endif
  free(line);
  if (fclose(manifest) != 0)
    result = -1;
  return result;
}

int todsetup_verify_lots(const char *gamedir, const char *manifest_path,
                        todsetup_progress_fn cb, void *ud)
{
  return process_lots(gamedir, NULL, manifest_path, cb, ud);
}

int todsetup_copy_verified(const char *gamedir, const char *dest_game,
                           const char *manifest_path, todsetup_progress_fn cb, void *ud)
{
  return dest_game ? process_lots(gamedir, dest_game, manifest_path, cb, ud) : -1;
}
