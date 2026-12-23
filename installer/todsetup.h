/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TODSETUP_H
#define TODSETUP_H

#include <stddef.h>

typedef void (*todsetup_progress_fn)(void *ud, const char *what, double fraction);

typedef struct {
  const char *game_dir, *dest, *package, *difficulty, *display, *profile_dir;
  int fullscreen, scale, coop, endgame, install_mods;
} todsetup_options;

/* A NULL difficulty selects easy if the mod is installed, otherwise base.
 * Progress fractions are per operation. Successful verification emits
 * "verify: ok" with fraction 1.0 before copy progress begins.
 * Returns 0 on success, 3 for a missing game directory, 4 for a digest
 * mismatch, or 5 for other failures. err may be NULL or have zero capacity. */
int todsetup_run_install(const todsetup_options *o, todsetup_progress_fn cb,
                         void *ud, char *err, size_t errcap);

/* Return the number of paths written, up to max. */
int todsetup_find_game(char (*out)[1024], int max);

/* The lot operations return 0 on success, 1 on a digest mismatch and -1
 * on a missing file, invalid manifest or other I/O error. Verification calls
 * cb with the filename and fraction -1.0 for each mismatching LOT; successful
 * entries receive a fraction between 0 and 1. */
int todsetup_verify_lots(const char *gamedir, const char *manifest_path,
                        todsetup_progress_fn cb, void *ud);
int todsetup_copy_verified(const char *gamedir, const char *dest_game,
                           const char *manifest_path,
                           todsetup_progress_fn cb, void *ud);
int todsetup_install_mods(const char *mods_src, const char *dest_mods,
                          todsetup_progress_fn cb, void *ud);

typedef struct {
  const char *game_dir, *mod_dir;
  const char *difficulty; /* base|easy|medium|hard */
  const char *display;    /* sharp|linear|sharp2x|crt */
  const char *profile_dir;
  int fullscreen, coop, endgame, scale;
} todsetup_settings;

int todsetup_write_settings(const char *path, const todsetup_settings *s);
int todsetup_write_launchers(const char *install_dir);

/* Returns storage owned by the installer, or NULL if the base is unavailable. */
const char *todsetup_default_install_dir(void);

/* Store the executable name for platforms without a native executable path. */
void todsetup_set_argv0(const char *argv0);
/* Write the parent of the executable's directory. Return 0 or -1 on error. */
int todsetup_default_package_dir(char *out, size_t cap);

/* Join a directory and name, returning -1 if the result does not fit. */
int todsetup_join(char *out, size_t cap, const char *dir, const char *name);

/* Expand and resolve a path, including a not-yet-existing suffix. */
int todsetup_normalize_path(const char *in, char *out, size_t cap);

#ifdef TODSETUP_INTERNAL
#define TODSETUP_PATH_CAP 4096
#define TODSETUP_GAME_MANIFEST "manifests/gog-1.2.18-en-installed.sha256"

int todsetup_mkdirs(const char *path);
void todsetup_parent(char *path);
int todsetup_copy_file(const char *src, const char *dst);
int todsetup_check_disjoint(const char *src, const char *dst);
#ifndef _WIN32
#include <stdbool.h>
#include <stdio.h>
#include <sys/stat.h>

int todsetup_open_dir(const char *path, bool create);
int todsetup_open_subdir(int dirfd, const char *name, bool create);
int todsetup_open_parent(const char *path, const char **name);
/* Return 1 when present, 0 when absent, or -1 on a symlink or other error. */
int todsetup_stat_at(int dirfd, const char *name, struct stat *st);
int todsetup_copy_at(const char *src, int dirfd, const char *name, bool executable);
FILE *todsetup_open_part(int dirfd, const char *name, char part[TODSETUP_PATH_CAP]);
/* Close the stream and publish on success, or discard the temporary file. */
int todsetup_finish_part(int dirfd, const char *name, const char *part,
                         FILE *stream, mode_t mode, int result);
int todsetup_copy_executable(const char *src, const char *dst);
#endif
#endif

#endif
