/* SPDX-License-Identifier: GPL-3.0-or-later */
#if !defined(__APPLE__)
#define _XOPEN_SOURCE 700
#endif
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#endif
#include "todsetup.h"
#include "core/sha256.h"
#include "platform/platform.h"

#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond) do { if (!(cond)) { \
  fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
  goto cleanup; \
} } while (0)

static int remove_entry(const char *path, const struct stat *st, int type,
                        struct FTW *info)
{
  (void)st; (void)type; (void)info;
  return remove(path);
}

static int write_bytes(const char *path, const void *data, size_t size)
{
  FILE *f = fopen(path, "wb");
  int ok;
  if (!f) return 0;
  ok = fwrite(data, 1, size, f) == size;
  return fclose(f) == 0 && ok;
}

static int same_bytes(const char *path, const void *data, size_t size)
{
  unsigned char buf[128];
  FILE *f = fopen(path, "rb");
  int ok;
  if (!f || size > sizeof buf) { if (f) fclose(f); return 0; }
  ok = fread(buf, 1, size, f) == size && memcmp(buf, data, size) == 0 &&
       fgetc(f) == EOF && !ferror(f);
  return fclose(f) == 0 && ok;
}

int main(void)
{
  static const unsigned char base[] = { 0, 1, 2, 3, 255 };
  static const unsigned char sequence[] = { 7, 8, 9, 0, 10 };
  static const unsigned char mod[] = { 42, 0, 99 };
  char root[] = TOD_TEST_TMP_DIR "/tod_installer_XXXXXX";
  char game[1024], lots[1024], path[1024], manifest[1024], dest[1024];
  char source_mods[1024], dest_mods[1024], settings_path[1024];
  char games[32][1024], hex1[65], hex2[65];
  char original_cwd[4096];
  uint8_t digest[32];
  struct stat st;
  FILE *f = NULL;
  tod_settings loaded;
  todsetup_settings settings;
  int result = 1, found = 0, count;
  const char *old_env = getenv("TODSETUP_GAMEDIR");
  char *saved_env = old_env ? strdup(old_env) : NULL;
  int had_env = old_env != NULL;
  const char *old_home = getenv("HOME");
  char *saved_home = old_home ? strdup(old_home) : NULL;
  int had_home = old_home != NULL;
  if (had_home && !saved_home) { free(saved_env); return 1; }

  if (had_env && !saved_env) return 1;
  if (!getcwd(original_cwd, sizeof original_cwd)) { free(saved_env); return 1; }
  if (!mkdtemp(root)) { free(saved_env); return 1; }
#define PATH(out, fmt, ...) CHECK(snprintf(out, sizeof(out), fmt, __VA_ARGS__) > 0 && strlen(out) < sizeof(out) - 1)
  PATH(game, "%s/game", root);
  PATH(lots, "%s/LotFiles", game);
  CHECK(mkdir(game, 0700) == 0 && mkdir(lots, 0700) == 0);
  PATH(path, "%s/Base.lot", lots);
  CHECK(write_bytes(path, base, sizeof base));
  PATH(path, "%s/LoadSequence.lot", lots);
  CHECK(write_bytes(path, sequence, sizeof sequence));
  tod_sha256_bytes(base, sizeof base, digest); tod_sha256_to_hex(digest, hex1);
  tod_sha256_bytes(sequence, sizeof sequence, digest); tod_sha256_to_hex(digest, hex2);
  PATH(manifest, "%s/manifest.sha256", root);
  f = fopen(manifest, "w"); CHECK(f != NULL);
  CHECK(fprintf(f, "%s  ./app/LotFiles/Base.lot\n%s  ./app/LotFiles/LoadSequence.lot\n", hex1, hex2) > 0);
  { int closed = fclose(f); f = NULL; CHECK(closed == 0); }
  CHECK(setenv("TODSETUP_GAMEDIR", game, 1) == 0);
  count = todsetup_find_game(games, 32);
  for (int i = 0; i < count; ++i) if (strcmp(games[i], game) == 0) found = 1;
  CHECK(found);
  CHECK(todsetup_verify_lots(game, manifest, NULL, NULL) == 0);
  PATH(dest, "%s/dest", root);
  CHECK(todsetup_copy_verified(game, dest, manifest, NULL, NULL) == 0);
  PATH(path, "%s/LotFiles/Base.lot", dest); CHECK(same_bytes(path, base, sizeof base));
  PATH(path, "%s/LotFiles/LoadSequence.lot", dest); CHECK(same_bytes(path, sequence, sizeof sequence));

  {
    char package[1024], expected[1024], resolved_root[4096], error[256];
    todsetup_options options = {0};
    PATH(package, "%s/package", root); CHECK(mkdir(package, 0700) == 0);
    PATH(path, "%s/manifests", package); CHECK(mkdir(path, 0700) == 0);
    PATH(path, "%s/manifests/gog-1.2.18-en-installed.sha256", package);
    f = fopen(path, "w"); CHECK(f != NULL);
    CHECK(fprintf(f, "%s  ./app/LotFiles/Base.lot\n%s  ./app/LotFiles/LoadSequence.lot\n", hex1, hex2) > 0);
    { int closed = fclose(f); f = NULL; CHECK(closed == 0); }
    PATH(path, "%s/bin", package); CHECK(mkdir(path, 0700) == 0);
    options.game_dir = "game";
    options.package = "package";
    options.dest = "relative-install/nested";
    options.difficulty = "base";
    options.display = "sharp2x";
    options.scale = 1;
    options.coop = 1;
    CHECK(setenv("HOME", root, 1) == 0);
    CHECK(chdir(root) == 0);
    CHECK(todsetup_run_install(&options, NULL, NULL, error, sizeof error) == 0);
    CHECK(chdir(original_cwd) == 0);
    PATH(settings_path, "%s/relative-install/nested/settings.ini", root);
    CHECK(realpath(root, resolved_root) != NULL);
    PATH(expected, "%s/relative-install/nested/game", resolved_root);
    tod_settings_init(&loaded);
    CHECK(tod_settings_load(&loaded, settings_path) == 0);
    CHECK(expected[0] == '/' && strcmp(tod_settings_get(&loaded, "game.dir", ""), expected) == 0);
  }

  PATH(path, "%s/Base.lot", lots);
  { unsigned char corrupt[sizeof base]; memcpy(corrupt, base, sizeof base); corrupt[1] ^= 1;
    CHECK(write_bytes(path, corrupt, sizeof corrupt)); }
  CHECK(todsetup_verify_lots(game, manifest, NULL, NULL) == 1);
  PATH(dest, "%s/bad-dest", root);
  CHECK(todsetup_copy_verified(game, dest, manifest, NULL, NULL) != 0);
  PATH(path, "%s/LotFiles/Base.lot", dest); CHECK(access(path, F_OK) != 0);
  PATH(path, "%s/LotFiles/Base.lot.part", dest); CHECK(access(path, F_OK) != 0);

  PATH(settings_path, "%s/settings.ini", root);
  settings = (todsetup_settings){game, NULL, "easy", "sharp2x", NULL, 0, 1, 0, 2};
  CHECK(todsetup_write_settings(settings_path, &settings) == 0);
  CHECK(stat(settings_path, &st) == 0 && (st.st_mode & 022) == 0);
  tod_settings_init(&loaded);
  CHECK(tod_settings_load(&loaded, settings_path) == 0);
  CHECK(strcmp(tod_settings_get(&loaded, "game.dir", ""), game) == 0);
  CHECK(strcmp(tod_settings_get(&loaded, "game.difficulty", ""), "easy") == 0);
  CHECK(strcmp(tod_settings_get(&loaded, "video.display", ""), "sharp2x") == 0);

  PATH(source_mods, "%s/mods", root); CHECK(mkdir(source_mods, 0700) == 0);
  PATH(path, "%s/nested", source_mods); CHECK(mkdir(path, 0700) == 0);
  PATH(path, "%s/nested/data.bin", source_mods); CHECK(write_bytes(path, mod, sizeof mod));
  PATH(dest_mods, "%s/mods-copy", root);
  CHECK(todsetup_install_mods(source_mods, dest_mods, NULL, NULL) == 0);
  PATH(path, "%s/nested/data.bin", dest_mods); CHECK(same_bytes(path, mod, sizeof mod));

  PATH(dest_mods, "%s/nested/overlap", source_mods);
  CHECK(todsetup_install_mods(source_mods, dest_mods, NULL, NULL) != 0);
  PATH(path, "%s/nested/data.bin", source_mods); CHECK(same_bytes(path, mod, sizeof mod));

  {
    char target[1024], link[1024];
    PATH(target, "%s/target.bin", root); CHECK(write_bytes(target, base, sizeof base));
    PATH(dest_mods, "%s/file-link", root); CHECK(mkdir(dest_mods, 0700) == 0);
    PATH(path, "%s/nested", dest_mods); CHECK(mkdir(path, 0700) == 0);
    PATH(link, "%s/nested/data.bin", dest_mods); CHECK(symlink(target, link) == 0);
    CHECK(todsetup_install_mods(source_mods, dest_mods, NULL, NULL) != 0);
    CHECK(same_bytes(target, base, sizeof base));

    PATH(dest_mods, "%s/dir-link", root); CHECK(mkdir(dest_mods, 0700) == 0);
    PATH(target, "%s/target-dir", root); CHECK(mkdir(target, 0700) == 0);
    PATH(path, "%s/data.bin", target); CHECK(write_bytes(path, base, sizeof base));
    PATH(link, "%s/nested", dest_mods); CHECK(symlink(target, link) == 0);
    CHECK(todsetup_install_mods(source_mods, dest_mods, NULL, NULL) != 0);
    CHECK(same_bytes(path, base, sizeof base));
  }
  {
    char target[1024], link[1024];
    PATH(target, "%s/launcher-target", root); CHECK(write_bytes(target, base, sizeof base));
    PATH(link, "%s/todport.sh", root); CHECK(symlink(target, link) == 0);
    CHECK(todsetup_write_launchers(root) != 0);
    CHECK(same_bytes(target, base, sizeof base));
  }
#ifdef __linux__
  {
    char install[1024], line[2048] = "", expected[2048];
    PATH(install, "%s/space \"dollar$back\\slash", root);
    CHECK(mkdir(install, 0700) == 0);
    CHECK(setenv("HOME", root, 1) == 0);
    CHECK(todsetup_write_launchers(install) == 0);
    PATH(path, "%s/.local/share/applications/todport.desktop", root);
    CHECK(stat(path, &st) == 0 && (st.st_mode & 022) == 0);
    f = fopen(path, "r"); CHECK(f != NULL);
    PATH(expected, "Exec=\"%s/space \\\\" "\"dollar\\\\$back\\\\\\\\slash/todport.sh\"\n", root);
    while (fgets(line, sizeof line, f) && strncmp(line, "Exec=", 5) != 0) {}
    CHECK(strcmp(line, expected) == 0);
    { int closed = fclose(f); f = NULL; CHECK(closed == 0); }
  }
#endif
  result = 0;
cleanup:
  if (f) fclose(f);
  if (chdir(original_cwd) != 0) result = 1;
  if (had_env) { if (setenv("TODSETUP_GAMEDIR", saved_env, 1) != 0) result = 1; }
  else if (unsetenv("TODSETUP_GAMEDIR") != 0) result = 1;
  free(saved_env);
  if (had_home) { if (setenv("HOME", saved_home, 1) != 0) result = 1; }
  else if (unsetenv("HOME") != 0) result = 1;
  free(saved_home);
  if (nftw(root, remove_entry, 16, FTW_DEPTH | FTW_PHYS) != 0) result = 1;
  return result;
}
