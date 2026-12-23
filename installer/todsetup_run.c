/* SPDX-License-Identifier: GPL-3.0-or-later */
#if !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif
#define TODSETUP_INTERNAL
#include "todsetup.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <unistd.h>
#endif

enum { EXIT_GAME = 3, EXIT_VERIFY = 4, EXIT_IO = 5 };

static int copy_tree(const char *src, const char *dst, int executable)
{
  DIR *dir;
  struct dirent *entry;
  int result = 0;
  if (todsetup_mkdirs(dst) != 0 || !(dir = opendir(src))) return -1;
  for (;;) {
    char from[TODSETUP_PATH_CAP], to[TODSETUP_PATH_CAP];
    struct stat st, target;
    errno = 0;
    entry = readdir(dir);
    if (!entry) {
      if (errno != 0) result = -1;
      break;
    }
    if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
    if (todsetup_join(from, sizeof from, src, entry->d_name) != 0 ||
        todsetup_join(to, sizeof to, dst, entry->d_name) != 0 ||
        lstat(from, &st) != 0) { result = -1; break; }
    if (lstat(to, &target) == 0) {
      if (S_ISLNK(target.st_mode)) { result = -1; break; }
      if (st.st_dev == target.st_dev && st.st_ino == target.st_ino) continue;
    } else if (errno != ENOENT) { result = -1; break; }
    if (S_ISDIR(st.st_mode)) {
      if (copy_tree(from, to, executable) != 0) { result = -1; break; }
    } else if (S_ISREG(st.st_mode)) {
      if ((executable ? todsetup_copy_executable(from, to) : todsetup_copy_file(from, to)) != 0) {
        result = -1; break;
      }
    } else { result = -1; break; }
  }
  if (closedir(dir) != 0) result = -1;
  return result;
}

static int copy_optional(const char *package, const char *dest, const char *name)
{
  char from[TODSETUP_PATH_CAP], to[TODSETUP_PATH_CAP];
  struct stat st, target;
  if (todsetup_join(from, sizeof from, package, name) != 0 ||
      todsetup_join(to, sizeof to, dest, name) != 0) return -1;
  if (lstat(from, &st) != 0) return errno == ENOENT ? 0 : -1;
  if (lstat(to, &target) == 0) {
    if (S_ISLNK(target.st_mode)) return -1;
    if (st.st_dev == target.st_dev && st.st_ino == target.st_ino) return 0;
  } else if (errno != ENOENT) return -1;
  if (S_ISDIR(st.st_mode)) return copy_tree(from, to, 0);
  return S_ISREG(st.st_mode) ? todsetup_copy_file(from, to) : -1;
}

static int install_error(int code, const char *message, char *err, size_t errcap)
{
  if (err && errcap) snprintf(err, errcap, "%s", message);
  return code;
}

#ifdef __APPLE__
static int record_install_location(const char *dest)
{
  static const char name[] = "install-location.txt";
  const char *default_dir = todsetup_default_install_dir();
  char part[TODSETUP_PATH_CAP];

  int dirfd = todsetup_open_dir(default_dir, true);
  if (dirfd < 0) return -1;
  FILE *f = todsetup_open_part(dirfd, name, part);
  int result = -1;
  if (f) {
    result = fprintf(f, "%s\n", dest) < 0 ? -1 : 0;
    result = todsetup_finish_part(dirfd, name, part, f, 0644, result);
  }
  close(dirfd);
  return result;
}
#endif

int todsetup_run_install(const todsetup_options *o, todsetup_progress_fn cb,
                         void *ud, char *err, size_t errcap)
{
  static const char *const extras[] = {"README.md", "LICENSE", "CREDITS.md", "CHANGELOG.md", "docs"};
  char manifest[TODSETUP_PATH_CAP], game_dest[TODSETUP_PATH_CAP];
  char mods_src[TODSETUP_PATH_CAP], mods_dest[TODSETUP_PATH_CAP];
  char mod_dir[TODSETUP_PATH_CAP], tier[TODSETUP_PATH_CAP];
  char bin_src[TODSETUP_PATH_CAP], bin_dest[TODSETUP_PATH_CAP], settings_path[TODSETUP_PATH_CAP];
  char game_path[TODSETUP_PATH_CAP], dest_path[TODSETUP_PATH_CAP];
  char package_path[TODSETUP_PATH_CAP], profile_path[TODSETUP_PATH_CAP];
  todsetup_options normalized;
  struct stat st;
  int result, have_mod = 0;

  if (err && errcap) err[0] = '\0';
  if (!o) return install_error(EXIT_IO, "installation options are required", err, errcap);
  normalized = *o;
  if (todsetup_normalize_path(o->game_dir, game_path, sizeof game_path) != 0)
    return install_error(EXIT_GAME, "game not found", err, errcap);
  if (todsetup_normalize_path(o->dest, dest_path, sizeof dest_path) != 0 ||
      todsetup_normalize_path(o->package, package_path, sizeof package_path) != 0 ||
      (o->profile_dir && todsetup_normalize_path(o->profile_dir, profile_path, sizeof profile_path) != 0))
    return install_error(EXIT_IO, "invalid package or destination path", err, errcap);
  normalized.game_dir = game_path;
  normalized.dest = dest_path;
  normalized.package = package_path;
  if (o->profile_dir) normalized.profile_dir = profile_path;
  o = &normalized;
  if (!o->game_dir || stat(o->game_dir, &st) != 0 || !S_ISDIR(st.st_mode))
    return install_error(EXIT_GAME, "game not found", err, errcap);
  if (!o->package || !o->dest || !*o->dest ||
      todsetup_join(manifest, sizeof manifest, o->package, TODSETUP_GAME_MANIFEST) != 0)
    return install_error(EXIT_IO, "invalid package or destination path", err, errcap);

  result = todsetup_verify_lots(o->game_dir, manifest, cb, ud);
  if (result == 1) return install_error(EXIT_VERIFY, "verify: digest mismatch", err, errcap);
  if (result != 0) return install_error(EXIT_IO, "verify: I/O error", err, errcap);
  if (cb) cb(ud, "verify: ok", 1.0);

  if (todsetup_join(game_dest, sizeof game_dest, o->dest, "game") != 0 ||
      todsetup_join(mods_src, sizeof mods_src, o->package, "mods") != 0 ||
      todsetup_join(mods_dest, sizeof mods_dest, o->dest, "mods") != 0 ||
      todsetup_join(mod_dir, sizeof mod_dir, mods_dest, "aklimovich-1.8") != 0 ||
      todsetup_join(tier, sizeof tier, mod_dir, "First Playthrough (Easy)") != 0 ||
      todsetup_join(bin_src, sizeof bin_src, o->package, "bin") != 0 ||
      todsetup_join(bin_dest, sizeof bin_dest, o->dest, "bin") != 0 ||
      todsetup_join(settings_path, sizeof settings_path, o->dest, "settings.ini") != 0)
    return install_error(EXIT_IO, "installation path is too long", err, errcap);

  if (todsetup_check_disjoint(o->package, o->dest) != 0)
    return install_error(EXIT_IO, errno == EINVAL ? "destination overlaps the package directory"
                                                  : "cannot check package and destination paths", err, errcap);
  if (todsetup_check_disjoint(o->game_dir, o->dest) != 0)
    return install_error(EXIT_IO, errno == EINVAL ? "destination overlaps the game directory"
                                                  : "cannot check game and destination paths", err, errcap);

  result = todsetup_copy_verified(o->game_dir, game_dest, manifest, cb, ud);
  if (result == 1) return install_error(EXIT_VERIFY, "copy: digest mismatch", err, errcap);
  if (result != 0) return install_error(EXIT_IO, "could not copy game files", err, errcap);
  if (copy_tree(bin_src, bin_dest, 1) != 0)
    return install_error(EXIT_IO, "could not copy package binaries", err, errcap);

  if (o->install_mods) {
    if (stat(mods_src, &st) == 0) {
      if (!S_ISDIR(st.st_mode) || todsetup_install_mods(mods_src, mods_dest, cb, ud) != 0)
        return install_error(EXIT_IO, "could not install mods", err, errcap);
      have_mod = stat(tier, &st) == 0 && S_ISDIR(st.st_mode);
    } else if (errno != ENOENT) {
      return install_error(EXIT_IO, "could not access package mods", err, errcap);
    }
  }

  for (size_t i = 0; i < sizeof extras / sizeof extras[0]; ++i)
    if (copy_optional(o->package, o->dest, extras[i]) != 0)
      return install_error(EXIT_IO, "could not copy package documentation", err, errcap);

  const char *difficulty = o->difficulty;
  if (!difficulty) difficulty = have_mod ? "easy" : "base";
  if (strcmp(difficulty, "base") && !have_mod)
    return install_error(EXIT_IO, "requested difficulty requires the installed mod", err, errcap);

  todsetup_settings settings = {
    .game_dir = game_dest, .mod_dir = have_mod ? mod_dir : NULL,
    .difficulty = difficulty, .display = o->display, .profile_dir = o->profile_dir,
    .fullscreen = o->fullscreen, .coop = o->coop, .endgame = o->endgame, .scale = o->scale,
  };
  if (todsetup_write_settings(settings_path, &settings) != 0)
    return install_error(EXIT_IO, "could not write settings.ini", err, errcap);
  if (todsetup_write_launchers(o->dest) != 0)
    return install_error(EXIT_IO, "could not write launchers", err, errcap);
#ifdef __APPLE__
  if (record_install_location(o->dest) != 0)
    fprintf(stderr, "warning: could not write install-location.txt\n");
#endif
  return 0;
}
