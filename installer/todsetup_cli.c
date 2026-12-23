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
#include <sys/stat.h>
#include <unistd.h>

enum { EXIT_USAGE = 2, EXIT_GAME = 3, EXIT_VERIFY = 4, EXIT_IO = 5 };

static void usage(FILE *f)
{
  fputs("Usage: todport-setup --auto [options]\n"
        "  --game DIR --dest DIR --package DIR --display M\n"
        "  --difficulty base|easy|medium|hard (default: easy with mods, base without)\n"
        "  --scale N\n"
        "  --windowed --fullscreen --coop N --endgame --no-mods\n"
        "  --verify-only --list-games --yes --help\n", f);
}

static int number(const char *s, int min, int max, int *out)
{
  char *end;
  long value;
  errno = 0;
  value = strtol(s, &end, 10);
  if (errno || end == s || *end || value < min || value > max) return -1;
  *out = (int)value;
  return 0;
}

static int absolute_path(char *out, size_t cap, const char *path)
{
  char cwd[TODSETUP_PATH_CAP];
  int n;
  if (path[0] == '~' && path[1] == '/') {
    const char *home = getenv("HOME");
    if (!home || !*home) return -1;
    n = snprintf(out, cap, "%s/%s", home, path + 2);
  } else if (path[0] == '/') n = snprintf(out, cap, "%s", path);
  else {
    if (!getcwd(cwd, sizeof cwd)) return -1;
    n = snprintf(out, cap, "%s/%s", cwd, path);
  }
  return n < 0 || (size_t)n >= cap ? -1 : 0;
}

static void progress(void *ud, const char *what, double fraction)
{
  int percent = (int)(fraction * 100.0 + 0.5);
  (void)ud;
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  printf("[%3d%%] %s\n", percent, what);
}

static void report_verification(void *ud, const char *what, double fraction)
{
  (void)ud;
  if (fraction < 0.0) fprintf(stderr, "verify: mismatch: %s\n", what);
}

static void install_progress(void *ud, const char *what, double fraction)
{
  int *verified = ud;
  if (!*verified) {
    if (strcmp(what, "verify: ok") == 0) {
      puts(what);
      *verified = 1;
    } else {
      report_verification(NULL, what, fraction);
    }
  } else if (fraction >= 0.0) {
    progress(NULL, what, fraction);
  }
}

int main(int argc, char **argv)
{
  const char *game = NULL, *dest_arg = NULL, *package_arg = NULL;
  const char *display = "sharp2x", *difficulty = NULL;
  char games[32][1024], package[TODSETUP_PATH_CAP], dest[TODSETUP_PATH_CAP];
  char game_expanded[TODSETUP_PATH_CAP];
  char err[256];
  int automatic = 0, verify_only = 0, list = 0, no_mods = 0;
  int fullscreen = 1, scale = 1, coop = 1, endgame = 0, verified = 0;
  struct stat st;

  todsetup_set_argv0(argv[0]);
  for (int i = 1; i < argc; ++i) {
    const char *arg = argv[i];
    if (!strcmp(arg, "--help")) { usage(stdout); return 0; }
    if (!strcmp(arg, "--auto")) automatic = 1;
    else if (!strcmp(arg, "--verify-only")) verify_only = 1;
    else if (!strcmp(arg, "--list-games")) list = 1;
    else if (!strcmp(arg, "--yes")) { /* Noninteractive mode needs no confirmation. */ }
    else if (!strcmp(arg, "--windowed")) fullscreen = 0;
    else if (!strcmp(arg, "--fullscreen")) fullscreen = 1;
    else if (!strcmp(arg, "--endgame")) endgame = 1;
    else if (!strcmp(arg, "--no-mods")) no_mods = 1;
    else if (!strcmp(arg, "--game") || !strcmp(arg, "--dest") ||
             !strcmp(arg, "--package") || !strcmp(arg, "--display") ||
             !strcmp(arg, "--difficulty") || !strcmp(arg, "--scale") || !strcmp(arg, "--coop")) {
      const char *value;
      if (++i >= argc || !*argv[i]) {
        if (!strcmp(arg, "--scale")) fputs("error: --scale must be 1-8\n", stderr);
        else if (!strcmp(arg, "--coop")) fputs("error: --coop must be 1-4\n", stderr);
        else usage(stderr);
        return EXIT_USAGE;
      }
      value = argv[i];
      if (!strcmp(arg, "--game")) game = value;
      else if (!strcmp(arg, "--dest")) dest_arg = value;
      else if (!strcmp(arg, "--package")) package_arg = value;
      else if (!strcmp(arg, "--display")) {
        if (strcmp(value, "sharp") && strcmp(value, "linear") && strcmp(value, "sharp2x") && strcmp(value, "crt")) return EXIT_USAGE;
        display = value;
      } else if (!strcmp(arg, "--difficulty")) {
        if (strcmp(value, "base") && strcmp(value, "easy") && strcmp(value, "medium") && strcmp(value, "hard")) return EXIT_USAGE;
        difficulty = value;
      }
      else if (!strcmp(arg, "--scale")) {
        if (number(value, 1, 8, &scale)) { fputs("error: --scale must be 1-8\n", stderr); return EXIT_USAGE; }
      } else if (number(value, 1, 4, &coop)) {
        fputs("error: --coop must be 1-4\n", stderr);
        return EXIT_USAGE;
      }
    } else { usage(stderr); return EXIT_USAGE; }
  }
  if (list) {
    int count = todsetup_find_game(games, 32);
    for (int i = 0; i < count; ++i) puts(games[i]);
    return 0;
  }
  if (!automatic && !verify_only) { usage(stderr); return EXIT_USAGE; }
  if (!game) {
    if (!todsetup_find_game(games, 32)) { fputs("game not found\n", stderr); return EXIT_GAME; }
    game = games[0];
  }
  if (game[0] == '~' && game[1] == '/') {
    if (absolute_path(game_expanded, sizeof game_expanded, game) != 0) {
      fputs("game not found\n", stderr);
      return EXIT_GAME;
    }
    game = game_expanded;
  }
  if (stat(game, &st) != 0 || !S_ISDIR(st.st_mode)) { fputs("game not found\n", stderr); return EXIT_GAME; }
  if ((package_arg ? absolute_path(package, sizeof package, package_arg) :
       todsetup_default_package_dir(package, sizeof package)) != 0) {
    fputs("error: cannot resolve package directory\n", stderr);
    return EXIT_IO;
  }
  if (verify_only) {
    char manifest[TODSETUP_PATH_CAP];
    int result;
    if (todsetup_join(manifest, sizeof manifest, package, TODSETUP_GAME_MANIFEST) != 0)
      return EXIT_IO;
    result = todsetup_verify_lots(game, manifest, report_verification, NULL);
    if (result == 1) return EXIT_VERIFY;
    if (result != 0) { fputs("verify: I/O error\n", stderr); return EXIT_IO; }
    puts("verify: ok");
    return 0;
  }
  if (!dest_arg) dest_arg = todsetup_default_install_dir();
  if (!dest_arg || absolute_path(dest, sizeof dest, dest_arg) != 0) {
    fputs("error: cannot resolve destination directory\n", stderr);
    return EXIT_IO;
  }
  if (todsetup_check_disjoint(package, dest) != 0) {
    fputs(errno == EINVAL ? "error: --dest overlaps --package\n" :
                             "error: cannot check package and destination paths\n", stderr);
    return EXIT_IO;
  }
  if (todsetup_check_disjoint(game, dest) != 0) {
    fputs(errno == EINVAL ? "error: --dest overlaps the game directory\n" :
                             "error: cannot check game and destination paths\n", stderr);
    return EXIT_IO;
  }
  todsetup_options options = {
    .game_dir = game, .dest = dest, .package = package,
    .difficulty = difficulty, .display = display, .profile_dir = NULL,
    .fullscreen = fullscreen, .scale = scale, .coop = coop,
    .endgame = endgame, .install_mods = !no_mods,
  };
  int result = todsetup_run_install(&options, install_progress, &verified, err, sizeof err);
  if (result != 0) {
    if (*err) fprintf(stderr, "%s\n", err);
    return result;
  }
  printf("Installed to %s. Run: %s/todport.sh\n", dest, dest);
  return 0;
}
