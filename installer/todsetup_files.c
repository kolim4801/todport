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

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifndef _WIN32
static int copy_tree(const char *src, int dirfd, todsetup_progress_fn cb,
                     void *ud)
{
  DIR *dir = opendir(src);
  struct dirent *entry;
  int result = 0;
  if (!dir) return -1;
  for (;;) {
    char from[TODSETUP_PATH_CAP];
    struct stat st, target;
    const char *name;
    errno = 0;
    entry = readdir(dir);
    if (!entry) {
      if (errno != 0) result = -1;
      break;
    }
    name = entry->d_name;
    if (!strcmp(name, ".") || !strcmp(name, ".."))
      continue;
    if (todsetup_join(from, sizeof from, src, name) != 0 ||
        lstat(from, &st) != 0) {
      result = -1;
      break;
    }
    if (S_ISDIR(st.st_mode)) {
      int child = todsetup_open_subdir(dirfd, name, true);
      if (child < 0) {
        result = -1;
        break;
      }
      result = copy_tree(from, child, cb, ud);
      close(child);
      if (result != 0) break;
    } else if (S_ISREG(st.st_mode)) {
      int present = todsetup_stat_at(dirfd, name, &target);
      if (present < 0) { result = -1; break; }
      if (present && st.st_dev == target.st_dev && st.st_ino == target.st_ino) continue;
      if (cb) cb(ud, from, 0.0);
      if (todsetup_copy_at(from, dirfd, name, false) != 0) {
        result = -1;
        break;
      }
    } else {
      result = -1;
      break;
    }
  }
  if (closedir(dir) != 0) result = -1;
  return result;
}
#endif

int todsetup_install_mods(const char *mods_src, const char *dest_mods,
                          todsetup_progress_fn cb, void *ud)
{
#ifdef _WIN32
  (void)mods_src; (void)dest_mods; (void)cb; (void)ud;
  return -1;
#else
  if (!mods_src || !dest_mods || todsetup_check_disjoint(mods_src, dest_mods) != 0)
    return -1;
  int dirfd = todsetup_open_dir(dest_mods, true);
  if (dirfd < 0) return -1;
  int result = copy_tree(mods_src, dirfd, cb, ud);
  close(dirfd);
  if (result == 0 && cb) cb(ud, mods_src, 1.0);
  return result;
#endif
}

static int write_value(FILE *f, const char *key, const char *value)
{
  if (!value) return 0;
  if (strchr(value, '\n') || strchr(value, '\r')) return -1;
  return fprintf(f, "%s=%s\n", key, value) < 0 ? -1 : 0;
}

int todsetup_write_settings(const char *path, const todsetup_settings *s)
{
  char temp[TODSETUP_PATH_CAP];
  FILE *f;
  int bad = 0;
  if (!path || !s) return -1;
#ifdef _WIN32
  int n = snprintf(temp, sizeof temp, "%s.XXXXXX", path);
  if (n < 0 || (size_t)n >= sizeof temp) return -1;
  if (_mktemp_s(temp, strlen(temp) + 1) != 0) return -1;
  f = fopen(temp, "wbx");
  if (!f) return -1;
#else
  const char *name;
  int dirfd = todsetup_open_parent(path, &name);
  if (dirfd < 0) return -1;
  f = todsetup_open_part(dirfd, name, temp);
  if (!f) { close(dirfd); return -1; }
#endif
  if (fprintf(f, "[video]\nwidth=800\nheight=600\nfullscreen=%d\nscale=%d\n",
              s->fullscreen, s->scale) < 0) bad = 1;
  if (write_value(f, "display", s->display) != 0 ||
      fprintf(f, "vsync=1\n\n[game]\n") < 0 ||
      write_value(f, "dir", s->game_dir) != 0 ||
      write_value(f, "mod_dir", s->mod_dir) != 0 ||
      write_value(f, "difficulty", s->difficulty) != 0 ||
      fprintf(f, "coop=%d\nendgame=%d\n", s->coop, s->endgame) < 0 ||
      write_value(f, "profile_dir", s->profile_dir) != 0) bad = 1;
#ifdef _WIN32
  if (fclose(f) != 0) bad = 1;
  if (!bad && !MoveFileExA(temp, path, MOVEFILE_REPLACE_EXISTING)) bad = 1;
  if (bad) { remove(temp); return -1; }
  return 0;
#else
  int result = todsetup_finish_part(dirfd, name, temp, f, 0644, bad ? -1 : 0);
  close(dirfd);
  return result;
#endif
}

#if defined(__linux__) && !defined(_WIN32)
static int desktop_quote(FILE *f, const char *s)
{
  if (fputc('"', f) == EOF) return -1;
  while (*s) {
    if (*s == '%' && fputc('%', f) == EOF) return -1;
    if ((*s == '"' || *s == '`' || *s == '$' || *s == '\\') &&
        fputs("\\\\", f) == EOF) return -1;
    if (*s == '\\') {
      if (fputs("\\\\", f) == EOF) return -1;
    } else if (*s == '\n' || *s == '\t' || *s == '\r') {
      if (fputc('\\', f) == EOF ||
          fputc(*s == '\n' ? 'n' : *s == '\t' ? 't' : 'r', f) == EOF) return -1;
    } else if (fputc((unsigned char)*s, f) == EOF) return -1;
    ++s;
  }
  return fputc('"', f) == EOF ? -1 : 0;
}
#endif

int todsetup_write_launchers(const char *install_dir)
{
  FILE *f;
  int bad;
  if (!install_dir) return -1;
#ifdef _WIN32
  char path[TODSETUP_PATH_CAP];
  if (todsetup_join(path, sizeof path, install_dir, "todport.bat") != 0)
    return -1;
  f = fopen(path, "wb");
  if (!f) return -1;
  bad = fputs("@echo off\r\ncd /d \"%~dp0\"\r\n"
              "bin\\todport.exe --settings settings.ini %*\r\n", f) == EOF;
  if (fclose(f) != 0) bad = 1;
  return bad ? -1 : 0;
#else
  char temp[TODSETUP_PATH_CAP];
  const char *name = "todport.sh";
  int dirfd = todsetup_open_dir(install_dir, false);
  if (dirfd < 0) return -1;
  f = todsetup_open_part(dirfd, name, temp);
  if (!f) { close(dirfd); return -1; }
  bad = fputs("#!/bin/sh\n"
              "script=$(readlink -f -- \"$0\" 2>/dev/null) || script=$0\n"
              "cd -- \"$(dirname -- \"$script\")\" || exit 1\n"
              "exec bin/todport --settings settings.ini \"$@\"\n", f) == EOF;
  int result = todsetup_finish_part(dirfd, name, temp, f, 0755, bad ? -1 : 0);
  close(dirfd);
  if (result != 0) return -1;
#ifdef __linux__
  {
    const char *home = getenv("HOME");
    const char *const dirs[] = {".local", "share", "applications"};
    char launcher[TODSETUP_PATH_CAP];
    if (!home || !*home || install_dir[0] != '/') return -1;
    if (todsetup_join(launcher, sizeof launcher, install_dir, name) != 0) return -1;
    dirfd = todsetup_open_dir(home, true);
    if (dirfd < 0) return -1;
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; ++i) {
      int child = todsetup_open_subdir(dirfd, dirs[i], true);
      close(dirfd);
      if (child < 0) return -1;
      dirfd = child;
    }
    name = "todport.desktop";
    f = todsetup_open_part(dirfd, name, temp);
    if (!f) { close(dirfd); return -1; }
    bad = fputs("[Desktop Entry]\nType=Application\nName=Throne of Darkness\nExec=", f) == EOF;
    if (desktop_quote(f, launcher) != 0 ||
        fputs("\nTerminal=false\nCategories=Game;\n", f) == EOF) bad = 1;
    result = todsetup_finish_part(dirfd, name, temp, f, 0644, bad ? -1 : 0);
    close(dirfd);
    if (result != 0) return -1;
  }
#endif
  return 0;
#endif
}

const char *todsetup_default_install_dir(void)
{
  static char path[TODSETUP_PATH_CAP];
  const char *base;
#ifdef _WIN32
  base = getenv("LOCALAPPDATA");
  if (!base || !*base || todsetup_join(path, sizeof path, base, "Throne of Darkness") != 0)
    return NULL;
#elif defined(__APPLE__)
  base = getenv("HOME");
  if (!base || !*base ||
      todsetup_join(path, sizeof path, base, "Library/Application Support/Throne of Darkness") != 0)
    return NULL;
#else
  base = getenv("HOME");
  if (!base || !*base || todsetup_join(path, sizeof path, base, ".local/share/todport") != 0)
    return NULL;
#endif
  return path;
}
