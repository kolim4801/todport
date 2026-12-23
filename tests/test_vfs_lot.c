/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/sha256.h"
#include "fmt/fmt.h"
#include "platform/platform.h"
#include "vfs/lot.h"
#include "vfs/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1; \
    } \
  } while (0)

enum { HISTORY_SIZE = 65536, HISTORY_MARK = HISTORY_SIZE + 1 - 0x4005 };
static const uint32_t initial_key = 0x13572468u;
static const uint32_t key_step = 0x29384175u;
static const uint32_t lot_magic = 0xBEEFFACEu;

static const uint8_t abcd_lzo[] = {
  0x15, 'A', 'B', 'C', 'D', 0xec, 0x00, 0x11, 0x00, 0x00
};
static const uint8_t cfg_text[] =
  "// seta ignored 1\n"
  "# seta ignored 2\n"
  "; seta ignored 3\n"
  "seta R_Mode 1\n"
  "seta r_mode 2\n"
  "seta title \"Synthetic settings\"\n"
  "seta \"ConnectionSpeed\" \"2\"\n";

typedef struct fixture_file {
  const char *tag;
  char path[512];
  bool owned;
} fixture_file;

typedef struct test_state {
  fixture_file base, patch, scratch;
  tod_lot *lot;
  tod_vfs *vfs;
  tod_fmt_cfg cfg;
} test_state;

typedef struct fixture_bytes {
  uint8_t *data;
  uint32_t size;
} fixture_bytes;

static uint64_t splitmix64(uint64_t value)
{
  value += UINT64_C(0x9e3779b97f4a7c15);
  value = (value ^ (value >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
  value = (value ^ (value >> 27)) * UINT64_C(0x94d049bb133111eb);
  return value ^ (value >> 31);
}

static FILE *open_fixture_rw(fixture_file *file)
{
  static uint64_t seq;
  if (file->owned) {
    if (remove(file->path) != 0)
      return NULL;
    file->owned = false;
  }
  ++seq;
  uint64_t nonce = splitmix64((uint64_t)time(NULL) ^ (uint64_t)clock() ^
                              (uint64_t)(uintptr_t)file ^ seq);
  FILE *fp = NULL;
  for (unsigned attempt = 0; attempt < 64; ++attempt) {
    int length = snprintf(file->path, sizeof(file->path),
                          TOD_TEST_TMP_DIR "/tod_test_%s_%016llx_%u.lot",
                          file->tag, (unsigned long long)nonce, attempt);
    if (length < 0 || (size_t)length >= sizeof(file->path))
      return NULL;
    fp = fopen(file->path, "w+bx");
    if (fp) {
      file->owned = true;
      break;
    }
  }
  return fp;
}

static bool write_fixture(fixture_file *file, const void *data, size_t size)
{
  FILE *fp = open_fixture_rw(file);
  if (!fp)
    return false;
  bool written = fwrite(data, 1, size, fp) == size;
  return fclose(fp) == 0 && written;
}

static void append(fixture_bytes *dst, const void *data, uint32_t size)
{
  memcpy(dst->data + dst->size, data, size);
  dst->size += size;
}

static void put_le(fixture_bytes *dst, uint32_t value, unsigned width)
{
  for (unsigned i = 0; i < width; ++i) {
    dst->data[dst->size++] = (uint8_t)value;
    value >>= 8;
  }
}

/* Encrypted blocks consume one key for the count and one per 32-bit payload
 * word, including a partial final word. Only comp bytes are stored. */
static void put_block(fixture_bytes *dst, uint8_t header, uint32_t decomp,
                      const uint8_t *payload, uint32_t comp, uint32_t *key)
{
  unsigned count_width = (header & 0x80u) ? 2u : 4u;
  uint32_t count = ((comp - 1u) << (4u * count_width)) | (decomp - 1u);
  put_le(dst, header ^ (key ? (uint8_t)*key : 0u), 1);
  put_le(dst, count ^ (key ? *key : 0u), count_width);
  if (!key) {
    append(dst, payload, comp);
    return;
  }

  *key += key_step;
  for (uint32_t i = 0; i < comp; i += 4u) {
    uint32_t word = 0;
    unsigned width = comp - i < 4u ? comp - i : 4u;
    for (unsigned j = 0; j < width; ++j)
      word |= (uint32_t)payload[i + j] << (8u * j);
    put_le(dst, word ^ *key, width);
    *key += key_step;
  }
}

static void put_name(fixture_bytes *dir, const void *name, uint32_t size)
{
  put_le(dir, size, 1);
  append(dir, name, size);
}

static void put_entry(fixture_bytes *dir, const char *name, uint32_t size,
                      uint32_t offset, uint32_t flags)
{
  put_name(dir, name, (uint32_t)strlen(name));
  put_le(dir, size, 4);
  put_le(dir, offset, 4);
  put_le(dir, flags, 4);
  put_le(dir, 0, 4); /* Extra data length. */
}

static void put_entry_utf16(fixture_bytes *dir, const uint8_t *name,
                            uint32_t name_size, uint32_t size,
                            uint32_t offset, uint32_t flags)
{
  put_name(dir, name, name_size);
  put_le(dir, flags, 4);
  if (!(flags & (TOD_LOT_FLAG_DELETED | TOD_LOT_FLAG_NO_PAYLOAD))) {
    put_le(dir, size, 4);
    put_le(dir, offset, 4);
  }
  put_le(dir, 0, 4);
}

static void finish_variant_a(fixture_bytes *archive, const fixture_bytes *dir)
{
  uint32_t index_start = archive->size;
  put_block(archive, 1, dir->size, dir->data, dir->size, NULL);
  put_le(archive, 0, 1);
  put_le(archive, archive->size - index_start, 4);
}

static bool make_base(fixture_file *file)
{
  static const uint8_t history_lzo[] = {0x12, '!', 0x14, 0x14, 0, 0x11, 0, 0};
  static const uint8_t history[HISTORY_SIZE] = {
    [HISTORY_MARK] = 'W', 'U', 'D', 'A', 'N', 'G'
  };
  uint8_t archive_data[HISTORY_SIZE + 512], dir_data[256];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};

  put_block(&archive, 4, 12, abcd_lzo, sizeof(abcd_lzo), NULL);
  put_le(&archive, 0, 1);
  uint32_t history_offset = archive.size;
  put_block(&archive, 1, HISTORY_SIZE, history, sizeof(history), NULL);
  put_block(&archive, 4, 7, history_lzo, sizeof(history_lzo), NULL);
  put_le(&archive, 0, 1);
  uint32_t raw_offset = archive.size;
  append(&archive, "verbatim", 8);

  put_le(&dir, lot_magic, 4);
  put_le(&dir, 2, 4);
  put_entry(&dir, "history.bin", HISTORY_SIZE + 7u, history_offset, 0);
  put_entry(&dir, "gone.bin", 8, raw_offset, TOD_LOT_FLAG_RAW);
  put_le(&dir, 1, 4);
  put_name(&dir, "SubDir", 6);
  put_le(&dir, 1, 4);
  put_entry(&dir, "Item.txt", 12, 0, 0);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  return write_fixture(file, archive.data, archive.size);
}

static bool make_patch(fixture_file *file)
{
  uint8_t archive_data[512], dir_data[256];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};
  append(&archive, "overlay", 7);
  append(&archive, cfg_text, sizeof(cfg_text) - 1u);

  put_le(&dir, lot_magic, 4);
  put_le(&dir, 3, 4);
  put_entry(&dir, "gone.bin", 0, 0, TOD_LOT_FLAG_DELETED);
  put_entry(&dir, "missing.bin", 0, 0, TOD_LOT_FLAG_NO_PAYLOAD);
  put_entry(&dir, "settings.cfg", sizeof(cfg_text) - 1u, 7, TOD_LOT_FLAG_RAW);
  put_le(&dir, 1, 4);
  put_name(&dir, "subdir", 6);
  put_le(&dir, 1, 4);
  put_entry(&dir, "item.txt", 7, 0, TOD_LOT_FLAG_RAW);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  return write_fixture(file, archive.data, archive.size);
}

static bool make_variant_b(fixture_file *file, uint8_t header_block,
                           const uint8_t bmp[4])
{
  static const uint8_t second_lzo[] = {
    0x15, 'E', 'F', 'G', 'H', 0xec, 0x00, 0x11, 0x00, 0x00
  };
  static const uint8_t surrogate[] = {0x3d, 0xd8, 0x00, 0xde};
  static const uint8_t deleted[] = {'D', 0}, no_payload[] = {'N', 0};
  uint8_t archive_data[512], dir_data[256], header_data[16];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};
  fixture_bytes header = {header_data, 0};

  uint32_t key = initial_key;
  put_block(&archive, 4, 12, abcd_lzo, sizeof(abcd_lzo), &key);
  put_le(&archive, (uint8_t)key, 1);
  uint32_t second_offset = archive.size;
  key = initial_key;
  put_block(&archive, 4, 12, second_lzo, sizeof(second_lzo), &key);
  put_le(&archive, (uint8_t)key, 1);

  put_le(&dir, 4, 4);
  put_entry_utf16(&dir, bmp, 4, 12, 0, 0);
  put_entry_utf16(&dir, surrogate, sizeof(surrogate), 12, second_offset, 0);
  put_entry_utf16(&dir, deleted, sizeof(deleted), 0, 0, TOD_LOT_FLAG_DELETED);
  put_entry_utf16(&dir, no_payload, sizeof(no_payload), 0, 0,
                  TOD_LOT_FLAG_NO_PAYLOAD);
  put_le(&dir, 0, 4);

  uint32_t index_start = archive.size;
  put_le(&header, 1, 4);
  put_le(&header, lot_magic, 4);
  put_le(&header, 1, 4);
  put_le(&header, initial_key ^ (13u * index_start * index_start), 4);
  put_block(&archive, header_block, header.size, header.data, header.size, NULL);
  put_le(&archive, 0, 1);

  key = initial_key;
  put_block(&archive, 1, dir.size, dir.data, dir.size, &key);
  put_le(&archive, (uint8_t)key, 1);
  put_le(&archive, archive.size - index_start, 4);
  return write_fixture(file, archive.data, archive.size);
}

static int cleanup(test_state *s)
{
  fixture_file *files[] = {&s->base, &s->patch, &s->scratch};
  int failed = 0;

  tod_lot_close(s->lot);
  tod_vfs_shutdown(s->vfs);
  tod_fmt_cfg_free(&s->cfg);
  for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
    if (files[i]->owned && remove(files[i]->path) != 0) {
      perror(files[i]->path);
      failed = 1;
    }
  }
  return failed;
}

static int test_sha256(test_state *s)
{
  static const struct {
    const char *message;
    const char *hex;
  } vectors[] = {
    {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
    {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
    {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
     "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"}
  };
  uint8_t actual[32], expected[32];
  char hex[65];

  uint8_t rnd_a[16], rnd_b[16];
  CHECK(tod_platform_random_bytes(NULL, 0));
  CHECK(!tod_platform_random_bytes(NULL, sizeof(rnd_a)));
  CHECK(tod_platform_random_bytes(rnd_a, sizeof(rnd_a)));
  CHECK(tod_platform_random_bytes(rnd_b, sizeof(rnd_b)));
  CHECK(memcmp(rnd_a, rnd_b, sizeof(rnd_a)) != 0);

  for (size_t i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
    CHECK(tod_sha256_parse_hex(vectors[i].hex, expected));
    tod_sha256_bytes(vectors[i].message, strlen(vectors[i].message), actual);
    CHECK(tod_sha256_eq(actual, expected));
    tod_sha256_to_hex(actual, hex);
    CHECK(strcmp(hex, vectors[i].hex) == 0);
  }
  CHECK(!tod_sha256_parse_hex("abc", expected));
  hex[0] = 'g';
  CHECK(!tod_sha256_parse_hex(hex, expected));
  actual[31] ^= 1u;
  CHECK(!tod_sha256_eq(actual, expected));

  CHECK(tod_sha256_parse_hex(vectors[1].hex, expected));
  FILE *tf = open_fixture_rw(&s->scratch);
  CHECK(tf != NULL);
  bool written = fwrite("abc", 1, 3, tf) == 3 && fflush(tf) == 0;
  rewind(tf);
  bool hashed = written && tod_sha256_stream(tf, actual);
  CHECK(fclose(tf) == 0 && hashed);
  CHECK(tod_sha256_eq(actual, expected));

  CHECK(tod_platform_sha256_file(s->scratch.path, actual));
  CHECK(tod_sha256_eq(actual, expected));
  CHECK(!tod_platform_sha256_file(TOD_TEST_TMP_DIR, actual));
  CHECK(!tod_platform_sha256_file("/proc/self/cmdline", actual));
  FILE *cg = fopen("/sys/fs/cgroup/cgroup.controllers", "rb");
  if (cg) {
    fclose(cg);
    CHECK(!tod_platform_sha256_file("/sys/fs/cgroup/cgroup.controllers", actual));
  }
  return 0;
}

static int check_lot_payload(const tod_lot *lot, const char *path,
                             size_t size, const char *suffix)
{
  const tod_lot_entry *entry = tod_lot_find(lot, path);
  uint8_t *data = NULL;
  size_t len = 0;
  size_t suffix_len = strlen(suffix);

  CHECK(entry != NULL);
  tod_lot_status status = tod_lot_read_entry(lot, entry, size, &data, &len);
  bool matches = status == TOD_LOT_OK && data && len == size &&
                 suffix_len <= len &&
                 memcmp(data + (len - suffix_len), suffix, suffix_len) == 0;
  free(data);
  CHECK(matches);
  return 0;
}

static int check_lot_read_error(const tod_lot *lot, const char *path,
                                size_t max_bytes, tod_lot_status expected)
{
  const tod_lot_entry *entry = tod_lot_find(lot, path);
  uint8_t *data = NULL;
  size_t len = 0;

  CHECK(entry != NULL);
  tod_lot_status status = tod_lot_read_entry(lot, entry, max_bytes, &data, &len);
  free(data);
  CHECK(status == expected);
  return 0;
}

static int check_vfs_read_error(const tod_vfs *vfs, const char *path,
                                tod_vfs_status expected)
{
  uint8_t *data = NULL;
  size_t len = 0;
  tod_vfs_status status = tod_vfs_read_all(vfs, path, 64, &data, &len);

  free(data);
  CHECK(status == expected);
  return 0;
}

static int test_base_and_overlay(test_state *s)
{
  tod_lot_info info;
  uint8_t digest[32];
  char patch_hex[65], wrong_hex[65];

  CHECK(make_base(&s->base));
  CHECK(make_patch(&s->patch));
  CHECK(tod_lot_open(s->base.path, &s->lot) == TOD_LOT_OK);
  CHECK(tod_lot_info_get(s->lot, &info));
  CHECK(info.version == 0 && !info.encrypted);
  CHECK(check_lot_payload(s->lot, "SubDir\\Item.txt", 12, "ABCDABCDABCD") == 0);
  CHECK(check_lot_payload(s->lot, "history.bin", HISTORY_SIZE + 7u, "!WUDANG") == 0);
  CHECK(check_lot_payload(s->lot, "gone.bin", 8, "verbatim") == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;

  uint8_t base_sha[32];
  CHECK(tod_platform_sha256_file(s->base.path, base_sha));
  CHECK(tod_lot_open_verified(s->base.path, base_sha, &s->lot) == TOD_LOT_OK);
  tod_lot_close(s->lot);
  s->lot = NULL;

  CHECK(tod_platform_sha256_file(s->patch.path, digest));
  tod_sha256_to_hex(digest, patch_hex);
  digest[0] ^= 1u;
  tod_sha256_to_hex(digest, wrong_hex);
  CHECK(tod_vfs_init(&s->vfs) == TOD_VFS_OK);
  CHECK(tod_vfs_mount_lot(s->vfs, s->patch.path, wrong_hex) == TOD_VFS_ERR_SHA256);
  CHECK(tod_vfs_layer_count(s->vfs) == 0);
  CHECK(tod_vfs_mount_lot(s->vfs, s->base.path, NULL) == TOD_VFS_OK);
  CHECK(tod_vfs_mount_lot(s->vfs, s->patch.path, patch_hex) == TOD_VFS_OK);
  CHECK(tod_vfs_layer_count(s->vfs) == 2);

  uint8_t *data = NULL;
  size_t len = 0;
  tod_vfs_status status = tod_vfs_read_all(s->vfs, "subdir\\item.txt", 64, &data, &len);
  bool overlay = status == TOD_VFS_OK && data && len == 7 &&
                 memcmp(data, "overlay", 7) == 0;
  free(data);
  CHECK(overlay);
  CHECK(!tod_vfs_exists(s->vfs, "gone.bin"));
  CHECK(check_vfs_read_error(s->vfs, "gone.bin", TOD_VFS_ERR_NOT_FOUND) == 0);
  CHECK(check_vfs_read_error(s->vfs, "missing.bin", TOD_VFS_ERR_NO_PAYLOAD) == 0);

  data = NULL;
  len = 0;
  status = tod_vfs_read_all(s->vfs, "settings.cfg", sizeof(cfg_text), &data, &len);
  tod_fmt_kind kind = tod_fmt_probe(data, len);
  free(data);
  CHECK(status == TOD_VFS_OK && kind == TOD_FMT_SETA_CFG);
  CHECK(tod_fmt_cfg_load_vfs(&s->cfg, s->vfs, "settings.cfg"));
  const char *mode = tod_fmt_cfg_get(&s->cfg, "R_Mode");
  const char *title = tod_fmt_cfg_get(&s->cfg, "title");
  CHECK(mode && strcmp(mode, "2") == 0);
  CHECK(title && strcmp(title, "Synthetic settings") == 0);
  const char *speed = tod_fmt_cfg_get(&s->cfg, "ConnectionSpeed");
  CHECK(speed && strcmp(speed, "2") == 0);
  const char empty_key[] = "seta \"\" \"x\"\n";
  CHECK(!tod_fmt_cfg_parse(&s->cfg, (const uint8_t *)empty_key,
                           sizeof(empty_key) - 1));
  speed = tod_fmt_cfg_get(&s->cfg, "ConnectionSpeed");
  CHECK(speed && strcmp(speed, "2") == 0);

  static const char bom_cfg[] = "\xEF\xBB\xBFseta R_Mode 7\n";
  tod_fmt_cfg cfg;
  tod_fmt_cfg_init(&cfg);
  bool parsed = tod_fmt_cfg_parse(&cfg, (const uint8_t *)bom_cfg,
                                  sizeof(bom_cfg) - 1u);
  const char *bom_mode = tod_fmt_cfg_get(&cfg, "R_Mode");
  bool mode_matches = bom_mode && strcmp(bom_mode, "7") == 0;
  tod_fmt_cfg_free(&cfg);
  CHECK(parsed && mode_matches);
  return 0;
}

static int test_variant_b(test_state *s)
{
  static const uint8_t bmp[] = {'C', 0, 0xe9, 0};
  tod_lot_info info;

  CHECK(make_variant_b(&s->scratch, 0x81, bmp));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_OK);
  CHECK(tod_lot_info_get(s->lot, &info));
  CHECK(info.version == 1 && info.encrypted);
  CHECK(info.initial_key == initial_key && info.entry_count == 4);
  CHECK(check_lot_payload(s->lot, "C\xC3\xA9", 12, "ABCDABCDABCD") == 0);
  CHECK(check_lot_payload(s->lot, "\xF0\x9F\x98\x80", 12, "EFGHEFGHEFGH") == 0);
  CHECK(check_lot_read_error(s->lot, "D", 64, TOD_LOT_ERR_NOT_FOUND) == 0);
  CHECK(check_lot_read_error(s->lot, "N", 64, TOD_LOT_ERR_NOT_FOUND) == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;

  CHECK(make_variant_b(&s->scratch, 0x01, bmp));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_FORMAT);
  return 0;
}

static int test_overlay_conflicts(test_state *s)
{
  uint8_t archive_data[256], dir_data[128];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};

  tod_vfs_shutdown(s->vfs);
  s->vfs = NULL;
  CHECK(tod_vfs_init(&s->vfs) == TOD_VFS_OK);
  CHECK(tod_vfs_mount_lot(s->vfs, s->base.path, NULL) == TOD_VFS_OK);

  append(&archive, "x", 1);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 1, 4);
  put_entry(&dir, "subdir", 1, 0, TOD_LOT_FLAG_RAW);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_vfs_mount_lot(s->vfs, s->scratch.path, NULL) == TOD_VFS_ERR_LOT);
  CHECK(tod_vfs_layer_count(s->vfs) == 1);
  CHECK(check_vfs_read_error(s->vfs, "subdir", TOD_VFS_ERR_NOT_FOUND) == 0);

  uint8_t *data = NULL;
  size_t len = 0;
  tod_vfs_status status = tod_vfs_read_all(s->vfs, "subdir/item.txt", 64,
                                          &data, &len);
  bool matches = status == TOD_VFS_OK && data && len == 12 &&
                 memcmp(data, "ABCDABCDABCD", 12) == 0;
  free(data);
  CHECK(matches);

  CHECK(tod_vfs_mount_lot(s->vfs, s->patch.path, NULL) == TOD_VFS_OK);
  archive.size = 0;
  dir.size = 0;
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 2, 4);
  put_entry(&dir, "gone.bin", 0, 0, TOD_LOT_FLAG_NO_PAYLOAD);
  put_entry(&dir, "HISTORY.bin", 0, 0, TOD_LOT_FLAG_NO_PAYLOAD);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_vfs_mount_lot(s->vfs, s->scratch.path, NULL) == TOD_VFS_OK);
  CHECK(tod_vfs_layer_count(s->vfs) == 3);
  data = NULL;
  len = 0;
  status = tod_vfs_read_all(s->vfs, "history.bin", HISTORY_SIZE + 7u, &data, &len);
  matches = status == TOD_VFS_OK && data && len == HISTORY_SIZE + 7u &&
            memcmp(data + len - 7u, "!WUDANG", 7) == 0;
  free(data);
  CHECK(matches);
  CHECK(!tod_vfs_exists(s->vfs, "gone.bin"));
  CHECK(check_vfs_read_error(s->vfs, "gone.bin", TOD_VFS_ERR_NOT_FOUND) == 0);
  /* Close the successful scratch mount before another test reuses its file. */
  tod_vfs_shutdown(s->vfs);
  s->vfs = NULL;
  return 0;
}

static int test_invalid_paths_and_aliases(test_state *s)
{
  static const char *const bad_names[] = {"a:b", "a.", "a ", "a\x7f"};
  static const struct {
    uint32_t first_flags, second_flags, first_size, second_size;
  } bad_aliases[] = {
    {TOD_LOT_FLAG_RAW, 0, 4, 4},
    {TOD_LOT_FLAG_RAW, TOD_LOT_FLAG_RAW, 4, 3},
    {0, 0, 4, 3}
  };
  uint8_t archive_data[256], dir_data[128];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};

  for (size_t i = 0; i < sizeof(bad_names) / sizeof(bad_names[0]); ++i) {
    archive.size = 0;
    dir.size = 0;
    put_le(&dir, lot_magic, 4);
    put_le(&dir, 1, 4);
    put_entry(&dir, bad_names[i], 0, 0, TOD_LOT_FLAG_RAW);
    put_le(&dir, 0, 4);
    finish_variant_a(&archive, &dir);
    CHECK(write_fixture(&s->scratch, archive.data, archive.size));
    CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_PATH);
  }

  archive.size = 0;
  dir.size = 0;
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 1, 4);
  put_entry(&dir, "sub", 0, 0, TOD_LOT_FLAG_RAW);
  put_le(&dir, 1, 4);
  put_name(&dir, "SUB", 3);
  put_le(&dir, 0, 4);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_DUP_PATH);

  static const uint8_t del_name[] = {'a', 0, 0x7f, 0};
  CHECK(make_variant_b(&s->scratch, 0x81, del_name));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_PATH);

  for (size_t i = 0; i < sizeof(bad_aliases) / sizeof(bad_aliases[0]); ++i) {
    archive.size = 0;
    dir.size = 0;
    put_block(&archive, 1, 4, (const uint8_t *)"ABCD", 4, NULL);
    put_le(&archive, 0, 1);
    put_le(&dir, lot_magic, 4);
    put_le(&dir, 2, 4);
    put_entry(&dir, "a.bin", bad_aliases[i].first_size, 0, bad_aliases[i].first_flags);
    put_entry(&dir, "b.bin", bad_aliases[i].second_size, 0, bad_aliases[i].second_flags);
    put_le(&dir, 0, 4);
    finish_variant_a(&archive, &dir);
    CHECK(write_fixture(&s->scratch, archive.data, archive.size));
    CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_FORMAT);
  }

  archive.size = 0;
  dir.size = 0;
  append(&archive, "ABCD", 4);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 2, 4);
  put_entry(&dir, "empty.bin", 0, 0, TOD_LOT_FLAG_RAW);
  put_entry(&dir, "raw.bin", 4, 0, TOD_LOT_FLAG_RAW);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  uint8_t expected[32];
  tod_sha256_bytes(archive.data, archive.size, expected);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_OK);
  CHECK(check_lot_payload(s->lot, "empty.bin", 0, "") == 0);
  CHECK(check_lot_payload(s->lot, "raw.bin", 4, "ABCD") == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;
  CHECK(tod_lot_open_verified(s->scratch.path, expected, &s->lot) == TOD_LOT_OK);
  CHECK(check_lot_payload(s->lot, "empty.bin", 0, "") == 0);
  CHECK(check_lot_payload(s->lot, "raw.bin", 4, "ABCD") == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;

  for (unsigned duplicate = 0; duplicate < 2; ++duplicate) {
    archive.size = 0;
    dir.size = 0;
    append(&archive, "AB", 2);
    put_le(&dir, lot_magic, 4);
    put_le(&dir, 0, 4);
    put_le(&dir, 2, 4);
    put_name(&dir, "MergeDir", 8);
    put_le(&dir, 1, 4);
    put_entry(&dir, duplicate ? "same.bin" : "a.bin", 1, 0, TOD_LOT_FLAG_RAW);
    put_le(&dir, 0, 4);
    put_name(&dir, "mergedir", 8);
    put_le(&dir, 1, 4);
    put_entry(&dir, duplicate ? "SAME.bin" : "b.bin", 1, 1, TOD_LOT_FLAG_RAW);
    put_le(&dir, 0, 4);
    finish_variant_a(&archive, &dir);
    CHECK(write_fixture(&s->scratch, archive.data, archive.size));
    tod_lot_status status = tod_lot_open(s->scratch.path, &s->lot);
    if (duplicate) {
      CHECK(status == TOD_LOT_ERR_DUP_PATH);
    } else {
      CHECK(status == TOD_LOT_OK);
      CHECK(check_lot_payload(s->lot, "mergedir/a.bin", 1, "A") == 0);
      CHECK(check_lot_payload(s->lot, "mergedir/b.bin", 1, "B") == 0);
      tod_lot_close(s->lot);
      s->lot = NULL;
    }
  }
  return 0;
}

static int test_malformed(test_state *s)
{
  static const uint8_t bad_distance_lzo[] = {
    0x15, 'A', 'B', 'C', 'D', 0xec, 0x01, 0x11, 0x00, 0x00
  };
  static const uint8_t bad_end_len_lzo[] = {
    0x15, 'A', 'B', 'C', 'D', 0xec, 0x00, 0x12, 0x00, 0x00
  };
  static const uint8_t end_flags_lzo[] = {
    0x15, 'A', 'B', 'C', 'D', 0x6c, 0x00, 0x11, 0x01, 0x00
  };
  static const uint8_t trailing_garbage_lzo[] = {
    0x15, 'A', 'B', 'C', 'D', 0xec, 0x00, 0x11, 0x00, 0x00, 0xff
  };
  uint8_t archive_data[512], dir_data[512];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};

  CHECK(tod_lot_open(TOD_TEST_TMP_DIR, &s->lot) == TOD_LOT_ERR_FORMAT);
  put_le(&archive, 16, 4);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_FORMAT);

  archive.size = 0;
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 1, 4);
  put_entry(&dir, "../evil", 0, 0, TOD_LOT_FLAG_RAW);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_PATH);

  archive.size = 0;
  dir.size = 0;
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 2, 4);
  put_entry(&dir, "Foo.txt", 0, 0, TOD_LOT_FLAG_RAW);
  put_entry(&dir, "foo.txt", 0, 0, TOD_LOT_FLAG_RAW);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_DUP_PATH);

  archive.size = 0;
  dir.size = 0;
  append(&archive, "0123456789", 10);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 2, 4);
  put_entry(&dir, "a.bin", 6, 0, TOD_LOT_FLAG_RAW);
  put_entry(&dir, "b.bin", 4, 4, TOD_LOT_FLAG_RAW);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_FORMAT);

  archive.size = 0;
  dir.size = 0;
  put_block(&archive, 2, 12, abcd_lzo, sizeof(abcd_lzo), NULL);
  put_le(&archive, 0, 1);
  uint32_t bad_distance_offset = archive.size;
  put_block(&archive, 4, 12, bad_distance_lzo, sizeof(bad_distance_lzo), NULL);
  put_le(&archive, 0, 1);
  uint32_t bad_end_len_offset = archive.size;
  put_block(&archive, 4, 12, bad_end_len_lzo, sizeof(bad_end_len_lzo), NULL);
  put_le(&archive, 0, 1);
  uint32_t end_flags_offset = archive.size;
  put_block(&archive, 4, 8, end_flags_lzo, sizeof(end_flags_lzo), NULL);
  put_le(&archive, 0, 1);
  uint32_t valid_offset = archive.size;
  put_block(&archive, 4, 12, abcd_lzo, sizeof(abcd_lzo), NULL);
  put_le(&archive, 0, 1);
  uint32_t trailing_garbage_offset = archive.size;
  put_block(&archive, 4, 12, trailing_garbage_lzo, sizeof(trailing_garbage_lzo),
            NULL);
  put_le(&archive, 0, 1);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 6, 4);
  put_entry(&dir, "codec.bin", 12, 0, 0);
  put_entry(&dir, "distance.bin", 12, bad_distance_offset, 0);
  put_entry(&dir, "end-len.bin", 12, bad_end_len_offset, 0);
  put_entry(&dir, "end-flags.bin", 8, end_flags_offset, 0);
  put_entry(&dir, "valid.bin", 12, valid_offset, 0);
  put_entry(&dir, "trailing.bin", 12, trailing_garbage_offset, 0);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_OK);
  CHECK(check_lot_read_error(s->lot, "codec.bin", 12,
                             TOD_LOT_ERR_UNSUPPORTED_CODEC) == 0);
  CHECK(check_lot_read_error(s->lot, "distance.bin", 12,
                             TOD_LOT_ERR_CORRUPT_DATA) == 0);
  CHECK(check_lot_read_error(s->lot, "end-len.bin", 12,
                             TOD_LOT_ERR_CORRUPT_DATA) == 0);
  CHECK(check_lot_payload(s->lot, "end-flags.bin", 8, "ABCDABCD") == 0);
  CHECK(check_lot_read_error(s->lot, "valid.bin", 11, TOD_LOT_ERR_LIMIT) == 0);
  tod_lot_entry oversized = {
    .offset = valid_offset,
    .size = TOD_LOT_MAX_DECOMP_BYTES + 1u,
    .flags = 0
  };
  uint8_t *data = NULL;
  size_t len = 0;
  tod_lot_status status =
      tod_lot_read_entry(s->lot, &oversized, SIZE_MAX, &data, &len);
  bool no_data = data == NULL;
  free(data);
  CHECK(status == TOD_LOT_ERR_LIMIT);
  CHECK(no_data);
  CHECK(check_lot_read_error(s->lot, "trailing.bin", 12,
                             TOD_LOT_ERR_CORRUPT_DATA) == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;

  uint8_t expected[32];
  tod_sha256_bytes(archive.data, archive.size, expected);
  CHECK(tod_lot_open_verified(s->scratch.path, expected, &s->lot) ==
        TOD_LOT_ERR_UNSUPPORTED_CODEC);

  archive.size = 0;
  dir.size = 0;
  put_block(&archive, 4, 12, trailing_garbage_lzo, sizeof(trailing_garbage_lzo),
            NULL);
  put_le(&archive, 0, 1);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 1, 4);
  put_entry(&dir, "trailing.bin", 12, 0, 0);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  tod_sha256_bytes(archive.data, archive.size, expected);
  CHECK(tod_lot_open_verified(s->scratch.path, expected, &s->lot) ==
        TOD_LOT_ERR_CORRUPT_DATA);

  archive.size = 0;
  dir.size = 0;
  put_block(&archive, 4, 12, abcd_lzo, sizeof(abcd_lzo), NULL);
  put_le(&archive, 0, 1);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 1, 4);
  put_entry(&dir, "oversized.bin", TOD_LOT_MAX_DECOMP_BYTES + 1u, 0, 0);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_LIMIT);

  archive.size = 0;
  dir.size = 0;
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 17, 4);
  for (uint32_t i = 0; i < 17u; ++i) {
    char name[16];
    snprintf(name, sizeof(name), "span%u.bin", (unsigned)i);
    put_le(&archive, 0, 1);
    put_entry(&dir, name, TOD_LOT_MAX_DECOMP_BYTES, i, 0);
  }
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_LIMIT);
  return 0;
}

static int test_verified_lot(test_state *s)
{
  uint8_t archive_data[128], dir_data[64];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};
  uint8_t expected[32], actual[32];

  append(&archive, "abc", 3);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 1, 4);
  put_entry(&dir, "raw.bin", 3, 0, TOD_LOT_FLAG_RAW);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  tod_sha256_bytes(archive.data, archive.size, expected);
  FILE *fp = open_fixture_rw(&s->scratch);
  CHECK(fp != NULL);
  CHECK(fwrite(archive.data, 1, archive.size, fp) == archive.size);
  CHECK(fflush(fp) == 0);
  CHECK(tod_sha256_stream(fp, actual));
  rewind(fp);
  CHECK(fgetc(fp) == 'a');
  CHECK(tod_sha256_eq(actual, expected));

  CHECK(tod_lot_open_verified(s->scratch.path, expected, &s->lot) == TOD_LOT_OK);
  for (size_t i = 0; i < 3; ++i)
    archive.data[i] ^= 0xffu;
  rewind(fp);
  CHECK(fwrite(archive.data, 1, archive.size, fp) == archive.size);
  CHECK(fflush(fp) == 0);
  CHECK(check_lot_payload(s->lot, "raw.bin", 3, "abc") == 0);
  CHECK(fclose(fp) == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;
  CHECK(tod_lot_open_verified(s->scratch.path, expected, &s->lot) ==
        TOD_LOT_ERR_SHA256);

  const uint32_t comp_offset = TOD_LOT_MAX_VERIFIED_BYTES;
  uint8_t buffer[64u * 1024u] = {0};
  fp = open_fixture_rw(&s->scratch);
  CHECK(fp != NULL);
  for (uint32_t offset = 0; offset < comp_offset; offset += sizeof(buffer))
    CHECK(fwrite(buffer, 1, sizeof(buffer), fp) == sizeof(buffer));

  archive.size = 0;
  dir.size = 0;
  put_block(&archive, 4, 12, abcd_lzo, sizeof(abcd_lzo), NULL);
  put_le(&archive, 0, 1);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 2, 4);
  put_entry(&dir, "pad.bin", comp_offset, 0, TOD_LOT_FLAG_RAW);
  put_entry(&dir, "comp.bin", 12, comp_offset, 0);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(fwrite(archive.data, 1, archive.size, fp) == archive.size);
  CHECK(fflush(fp) == 0);

  CHECK(fseek(fp, 0, SEEK_SET) == 0);
  tod_sha256_ctx hash;
  tod_sha256_init(&hash);
  size_t count;
  while ((count = fread(buffer, 1, sizeof(buffer), fp)) != 0)
    tod_sha256_update(&hash, buffer, count);
  CHECK(!ferror(fp));
  tod_sha256_final(&hash, expected);

  CHECK(tod_lot_open_verified(s->scratch.path, expected, &s->lot) == TOD_LOT_OK);
  CHECK(check_lot_payload(s->lot, "comp.bin", 12, "ABCDABCDABCD") == 0);
  CHECK(fseek(fp, comp_offset, SEEK_SET) == 0);
  CHECK(fputc(0, fp) != EOF);
  CHECK(fflush(fp) == 0);
  CHECK(check_lot_read_error(s->lot, "comp.bin", 12, TOD_LOT_ERR_SHA256) == 0);
  CHECK(fclose(fp) == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;
  CHECK(remove(s->scratch.path) == 0);
  s->scratch.owned = false;
  return 0;
}

static int test_compressed_blocks(test_state *s, bool separate_entries)
{
  static const uint8_t zeros[HISTORY_SIZE] = {0};
  uint8_t small_archive[256], dir_data[128];
  uint8_t *archive_data = separate_entries ? calloc(1, HISTORY_SIZE + 512u) : NULL;
  CHECK(!separate_entries || archive_data != NULL);
  uint32_t first_size = separate_entries ? HISTORY_SIZE + 12u : 24u;
  fixture_bytes archive = {separate_entries ? archive_data : small_archive, 0};
  fixture_bytes dir = {dir_data, 0};

  if (separate_entries)
    put_block(&archive, 1, HISTORY_SIZE, zeros, HISTORY_SIZE, NULL);
  else
    put_block(&archive, 4, 12, abcd_lzo, sizeof(abcd_lzo), NULL);
  uint32_t second_offset = archive.size;
  put_block(&archive, 4, 12, abcd_lzo, sizeof(abcd_lzo), NULL);
  put_le(&archive, 0, 1);

  put_le(&dir, lot_magic, 4);
  put_le(&dir, separate_entries ? 2 : 1, 4);
  put_entry(&dir, "first.bin", first_size, 0, 0);
  if (separate_entries)
    put_entry(&dir, "second.bin", 12, second_offset, 0);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  bool written = write_fixture(&s->scratch, archive.data, archive.size);
  free(archive_data);
  CHECK(written);
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_OK);

  const tod_lot_entry *entry = tod_lot_find(s->lot, "first.bin");
  uint8_t *data = NULL;
  size_t size = 0;
  CHECK(entry != NULL);
  tod_lot_status status = tod_lot_read_entry(s->lot, entry, first_size, &data, &size);
  free(data);
  CHECK(status == TOD_LOT_ERR_FORMAT);
  if (separate_entries)
    CHECK(check_lot_payload(s->lot, "second.bin", 12, "ABCDABCDABCD") == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;
  return 0;
}

static int test_missing_entry_terminator(test_state *s)
{
  uint8_t archive_data[128], dir_data[64];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};

  put_block(&archive, 4, 12, abcd_lzo, sizeof(abcd_lzo), NULL);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 1, 4);
  put_entry(&dir, "entry.bin", 12, 0, 0);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_OK);

  CHECK(check_lot_read_error(s->lot, "entry.bin", 12, TOD_LOT_ERR_FORMAT) == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;

  uint8_t expected[32];
  tod_sha256_bytes(archive.data, archive.size, expected);
  CHECK(tod_lot_open_verified(s->scratch.path, expected, &s->lot) ==
        TOD_LOT_ERR_FORMAT);
  return 0;
}

static int test_zero_length_compressed(test_state *s)
{
  uint8_t archive_data[128] = {0x00, 0x04}, dir_data[96];
  fixture_bytes archive = {archive_data, 2}, dir = {dir_data, 0};

  put_le(&dir, lot_magic, 4);
  put_le(&dir, 2, 4);
  put_entry(&dir, "zero_ok.bin", 0, 0, 0);
  put_entry(&dir, "zero_bad.bin", 0, 1, 0);
  put_le(&dir, 0, 4);
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_OK);

  const tod_lot_entry *entry = tod_lot_find(s->lot, "zero_ok.bin");
  CHECK(entry != NULL);
  uint8_t *data = NULL;
  size_t size = 1;
  tod_lot_status status = tod_lot_read_entry(s->lot, entry, 1, &data, &size);
  free(data);
  CHECK(status == TOD_LOT_OK);
  CHECK(size == 0);
  CHECK(check_lot_read_error(s->lot, "zero_bad.bin", 1, TOD_LOT_ERR_FORMAT) == 0);
  tod_lot_close(s->lot);
  s->lot = NULL;
  return 0;
}

static int test_missing_index_terminator(test_state *s)
{
  uint8_t archive_data[128], dir_data[64];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};

  append(&archive, "abc", 3);
  put_le(&dir, lot_magic, 4);
  put_le(&dir, 1, 4);
  put_entry(&dir, "raw.bin", 3, 0, TOD_LOT_FLAG_RAW);
  put_le(&dir, 0, 4);
  uint32_t index_start = archive.size;
  put_block(&archive, 1, dir.size, dir.data, dir.size, NULL);
  put_le(&archive, archive.size - index_start, 4);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_FORMAT);
  return 0;
}

static int test_long_nested_path(test_state *s)
{
  enum { levels = 20, name_size = 210 };
  uint8_t name[name_size];
  uint8_t dir_data[4 + levels * (4 + 4 + 1 + name_size) + 8];
  uint8_t archive_data[sizeof(dir_data) + 10];
  fixture_bytes archive = {archive_data, 0}, dir = {dir_data, 0};

  memset(name, 'a', sizeof(name));
  put_le(&dir, lot_magic, 4);
  for (unsigned i = 0; i < levels; ++i) {
    put_le(&dir, 0, 4); /* No files at this level. */
    put_le(&dir, 1, 4);
    put_name(&dir, name, sizeof(name));
  }
  put_le(&dir, 0, 4); /* Leaf file count. */
  put_le(&dir, 0, 4); /* Leaf subdirectory count. */
  finish_variant_a(&archive, &dir);
  CHECK(write_fixture(&s->scratch, archive.data, archive.size));
  CHECK(tod_lot_open(s->scratch.path, &s->lot) == TOD_LOT_ERR_LIMIT);
  return 0;
}

static int test_fmt_probe(void)
{
  static const char bom_decl[] = "\xEF\xBB\xBF<?xml";
  static const char bom_root[] = "\xEF\xBB\xBF<root/>";
  static const char utf16le_root[] = "\xFF\xFE<\0r\0o\0o\0t\0/\0>\0";
  static const char utf16be_root[] = "\xFE\xFF\0<\0r\0o\0o\0t\0/\0>";
  static const char utf16le_decl[] = "\xFF\xFE<\0?\0x\0m\0l\0";
  static const char utf16le_no_bom[] = "<\0?\0x\0m\0l\0?\0>\0<\0r\0/\0>\0";
  static const char utf16le_space[] = " \0<\0r\0/\0>\0";
  static const char utf16be_no_bom[] = "\0<\0?\0x\0m\0l\0?\0>\0<\0r\0/\0>";
  static const char utf16be_non_xml[] = "\0 \0x";
  static const char utf16le_controls[] =
    "\xFF\xFE<\0r\0>\0\x7f\0\x85\0<\0/\0r\0>\0";
  static const char comment_root[] = "<!-- lead -->\n<root/>";
  static const char bom_comment_decl[] = "\xEF\xBB\xBF<!-- bom -->\n<?xml version=\"1.0\"?>";
  static const char unclosed_comment[] = "<!-- unclosed";
  static const char comment_only[] = "<!-- only -->";
  static const char stylesheet_root[] =
    "<?xml-stylesheet type=\"text/xsl\" href=\"a.xsl\"?>\n<root/>";
  static const char custom_pi_root[] = "<?custom-pi data?>\n<root/>";
  static const char unclosed_stylesheet[] = "<?xml-stylesheet unclosed";
  static const char pi_only[] = "<?pi only?>";
  static const char doctype_root[] =
    "<!DOCTYPE root [ <!ELEMENT root EMPTY> <!-- > --> ]><root/>";
  static const char unclosed_doctype[] = "<!DOCTYPE root [ <!ELEMENT root EMPTY> ";
  static const char doctype_pi[] = "<!DOCTYPE root [ <?pi [ \"' ?> ]><root/>";
  static const char unclosed_doctype_pi[] = "<!DOCTYPE root [ <?pi unclosed ]><root/>";

  _Static_assert(sizeof(utf16le_root) - 1u == 16u, "UTF-16LE root byte count");
  _Static_assert(sizeof(utf16be_root) - 1u == 16u, "UTF-16BE root byte count");
  _Static_assert(sizeof(utf16le_decl) - 1u == 12u, "UTF-16LE declaration byte count");
  _Static_assert(sizeof(utf16le_no_bom) - 1u == 22u, "BOM-less UTF-16LE byte count");
  _Static_assert(sizeof(utf16le_space) - 1u == 10u, "UTF-16LE with space byte count");
  _Static_assert(sizeof(utf16be_no_bom) - 1u == 22u, "BOM-less UTF-16BE byte count");
  _Static_assert(sizeof(utf16be_non_xml) - 1u == 4u, "Non-XML byte count");

  static const unsigned char s8_minimal[] = {
      'S', 'P', 'R', '8', 'v', '3', '.', '1',
      62, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0x2c, 0, 0, 0, 0x28, 0, 0, 0,
      0x2c, 0, 0, 0,
      1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0x02};
  _Static_assert(sizeof(s8_minimal) == 62u, "Minimal SPR8v3.1 size");
  CHECK(tod_fmt_probe("SPR8v3.1", 8) == TOD_FMT_SPR8_V31);
  CHECK(tod_fmt_probe(s8_minimal, 40) == TOD_FMT_SPR8_V31);
  CHECK(tod_fmt_probe(s8_minimal, sizeof(s8_minimal)) == TOD_FMT_SPR8_V31);
  CHECK(tod_fmt_probe("RIFF\0\0\0\0WAVE", 12) == TOD_FMT_WAV);
  CHECK(tod_fmt_probe("BIKi\0", 5) == TOD_FMT_BINK);
  CHECK(tod_fmt_probe("BIKf\0", 5) == TOD_FMT_BINK);
  CHECK(tod_fmt_probe("BIKE", 4) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("BIK\0", 4) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("ID3\x03", 4) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("ID3\x03\x00\x00\x00\x00\x00\x00", 10) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("ID3\x03\x00\x00\x00\x00\x00\x00" "fLaC", 14) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("ID3\x03\x00\x00\x00\x00\x00\x00\xFF\xFB\x90\x00", 14) == TOD_FMT_MP3);
  CHECK(tod_fmt_probe("ID3\x02\x00\x20\x00\x00\x00\x00\xFF\xFB\x90\x00", 14) ==
        TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("ID3\x03\x00\x10\x00\x00\x00\x00\xFF\xFB\x90\x00", 14) ==
        TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("ID3\x04\x00\x08\x00\x00\x00\x00\xFF\xFB\x90\x00", 14) ==
        TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("ID3\x04\x00\x10\x00\x00\x00\x00"
                      "3DI\x04\x00\x10\x00\x00\x00\x00"
                      "\xFF\xFB\x90\x00", 24) == TOD_FMT_MP3);
  CHECK(tod_fmt_probe("ID3\x04\x00\x10\x00\x00\x00\x00"
                      "BAD\x04\x00\x10\x00\x00\x00\x00"
                      "\xFF\xFB\x90\x00", 24) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("ID3\x04\x00\x10\x00\x00\x00\x00"
                      "3DI\x04\x00\x10\x00\x00\x00\x01"
                      "\xFF\xFB\x90\x00", 24) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("\xFF\xFB\x90\x00", 4) == TOD_FMT_MP3);
  CHECK(tod_fmt_probe("\xFF\xFB\x90\x02", 4) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("\xFF\xFE\x41\x00", 4) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("\xFF\xFD\x90\x00", 4) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("\xFF\xFF\x90\x00", 4) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("\xFF\xFB\xF0\x00", 4) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("XML.BIN\0\x01", 9) == TOD_FMT_UNKNOWN);
  static const unsigned char xml_bin_ansi[] = {
      /* 12-byte payload (count stores 12 - 1 = 0x0b) + 0x00 EOF */
      0x81, 0x0b, 0x0b, 0x01, 'A', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00};
  static const unsigned char xml_bin_utf16le[] = {
      /* 13-byte payload (count stores 13 - 1 = 0x0c) + 0x00 EOF */
      0, 0, 0, 0, 0x81, 0x0c, 0x0c, 0x02, 'A', 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00};
  CHECK(tod_fmt_probe(xml_bin_ansi, sizeof(xml_bin_ansi)) == TOD_FMT_XML_BIN);
  CHECK(tod_fmt_probe(xml_bin_utf16le, sizeof(xml_bin_utf16le)) ==
        TOD_FMT_XML_BIN);
  CHECK(tod_fmt_probe("  <?xml", 7) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(bom_decl, sizeof(bom_decl) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(bom_root, sizeof(bom_root) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(utf16le_root, sizeof(utf16le_root) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(utf16be_root, sizeof(utf16be_root) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(utf16le_decl, sizeof(utf16le_decl) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(utf16le_no_bom, sizeof(utf16le_no_bom) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(utf16le_space, sizeof(utf16le_space) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(utf16be_no_bom, sizeof(utf16be_no_bom) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(utf16be_non_xml, sizeof(utf16be_non_xml) - 1u) ==
        TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe(utf16le_controls, sizeof(utf16le_controls) - 1u) ==
        TOD_FMT_XML);
  CHECK(tod_fmt_probe("<root>\x7f</root>", sizeof("<root>\x7f</root>") - 1u) ==
        TOD_FMT_XML);
  CHECK(tod_fmt_probe("<root>\xC2\x85</root>", sizeof("<root>\xC2\x85</root>") - 1u) ==
        TOD_FMT_XML);
  CHECK(tod_fmt_probe("<root>\v</root>", sizeof("<root>\v</root>") - 1u) ==
        TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe("seta a 1\x7f\n", sizeof("seta a 1\x7f\n") - 1u) ==
        TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe(comment_root, sizeof(comment_root) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(bom_comment_decl, sizeof(bom_comment_decl) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(unclosed_comment, sizeof(unclosed_comment) - 1u) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe(comment_only, sizeof(comment_only) - 1u) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe(stylesheet_root, sizeof(stylesheet_root) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(custom_pi_root, sizeof(custom_pi_root) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(unclosed_stylesheet, sizeof(unclosed_stylesheet) - 1u) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe(pi_only, sizeof(pi_only) - 1u) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe(doctype_root, sizeof(doctype_root) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(unclosed_doctype, sizeof(unclosed_doctype) - 1u) == TOD_FMT_UNKNOWN);
  CHECK(tod_fmt_probe(doctype_pi, sizeof(doctype_pi) - 1u) == TOD_FMT_XML);
  CHECK(tod_fmt_probe(unclosed_doctype_pi, sizeof(unclosed_doctype_pi) - 1u) ==
        TOD_FMT_UNKNOWN);
  static const struct {
    const char *xml;
    tod_fmt_kind expected;
  } xml_cases[] = {
    {"<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?><root>caf\xE9</root>", TOD_FMT_XML},
    {"<?xml version='1.0' encoding='iso-8859-1'?><!-- caf\xE9 --><root/>", TOD_FMT_XML},
    {"<?xml version=\"1.0\" encoding=\"windows-1252\"?><root>\x80</root>", TOD_FMT_XML},
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?><root>caf\xE9</root>", TOD_FMT_UNKNOWN},
    {"<root>caf\xE9</root>", TOD_FMT_UNKNOWN},
    {"<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?><root>\x01</root>", TOD_FMT_UNKNOWN},
    {"<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>not xml", TOD_FMT_UNKNOWN},
    {"<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?><?xml", TOD_FMT_UNKNOWN}
  };
  for (size_t i = 0; i < sizeof(xml_cases) / sizeof(xml_cases[0]); ++i) {
    CHECK(tod_fmt_probe(xml_cases[i].xml, strlen(xml_cases[i].xml)) ==
          xml_cases[i].expected);
  }
  CHECK(tod_fmt_probe(cfg_text, sizeof(cfg_text) - 1u) == TOD_FMT_SETA_CFG);
  CHECK(tod_fmt_probe("\x01\x02\x03\x04", 4) == TOD_FMT_UNKNOWN);

  static const uint8_t keep_cfg[] = "seta keep 42\n";
  static const char *const invalid_cfg[] = {
    "seta a \xFF\n", "seta a \x01\n", "seta a \x7f\n", "seta a \xC2\x85\n",
    "seta a \v\n", "seta a \f\n",
    "   \n", "# comment only\n", "hello world\n", "<root>xml</root>\n",
    "hello\nseta a 1\n", "setr bad_only_one\n", "exec\n", "Bind \"1\" \"A\" extra\n",
    "seta k // comment\n", "seta k # comment\n", "seta k ; comment\n",
    "setr k // comment\n", "Bind \"1\" # comment\n", "exec // comment\n",
    "seta // k\n",
    "seta k foo\"bar\n", "seta k\"x v\n", "seta k foo\"\n", "exec foo\"bar\n"
  };
  tod_fmt_cfg cfg;
  tod_fmt_cfg_init(&cfg);
  CHECK(tod_fmt_cfg_parse(&cfg, keep_cfg, sizeof(keep_cfg) - 1u));
  CHECK(!tod_fmt_cfg_parse(&cfg, (const uint8_t *)"", 0));
  CHECK(tod_fmt_cfg_get(&cfg, "keep") &&
        strcmp(tod_fmt_cfg_get(&cfg, "keep"), "42") == 0);
  CHECK(tod_fmt_probe("", 0) == TOD_FMT_UNKNOWN);
  for (size_t i = 0; i < sizeof(invalid_cfg) / sizeof(invalid_cfg[0]); ++i) {
    CHECK(tod_fmt_probe(invalid_cfg[i], strlen(invalid_cfg[i])) ==
          (strcmp(invalid_cfg[i], "<root>xml</root>\n") == 0 ?
           TOD_FMT_XML : TOD_FMT_UNKNOWN));
    CHECK(!tod_fmt_cfg_parse(&cfg, (const uint8_t *)invalid_cfg[i],
                             strlen(invalid_cfg[i])));
    const char *keep = tod_fmt_cfg_get(&cfg, "keep");
    CHECK(keep && strcmp(keep, "42") == 0);
  }
  static const uint8_t realistic_cfg[] =
    "# header\n"
    "setr \"DefaultFrameRate\" \"18\"\n"
    "exec \"config\\\\options.cfg\"\n"
    "Bind \"5\" \"\"\n"
    "seta \"FrameRate\" \"18\"\n";
  CHECK(tod_fmt_probe(realistic_cfg, sizeof(realistic_cfg) - 1u) == TOD_FMT_SETA_CFG);
  CHECK(tod_fmt_cfg_parse(&cfg, realistic_cfg, sizeof(realistic_cfg) - 1u));
  const char *frame_rate = tod_fmt_cfg_get(&cfg, "FrameRate");
  CHECK(frame_rate && strcmp(frame_rate, "18") == 0);
  CHECK(tod_fmt_cfg_get(&cfg, "keep") == NULL);

  static const char mixed_case_cfg[] = "SETA \"UpperKey\" \"1\"\nSeTa MixedKey 2\n";
  CHECK(tod_fmt_probe(mixed_case_cfg, sizeof(mixed_case_cfg) - 1u) == TOD_FMT_SETA_CFG);
  CHECK(tod_fmt_cfg_parse(&cfg, (const uint8_t *)mixed_case_cfg,
                         sizeof(mixed_case_cfg) - 1u));
  const char *upper = tod_fmt_cfg_get(&cfg, "upperkey");
  const char *mixed = tod_fmt_cfg_get(&cfg, "mixedkey");
  CHECK(upper && strcmp(upper, "1") == 0);
  CHECK(mixed && strcmp(mixed, "2") == 0);

  static const char overwrite[] = "SETA k0 2\n";
  size_t capacity = (TOD_FMT_CFG_MAX_ENTRIES + 1u) *
                    (sizeof("seta kNNN 1\n") - 1u) + sizeof(overwrite);
  char *entries = malloc(capacity);
  CHECK(entries != NULL);
  size_t len = 0;
  for (size_t i = 0; i < TOD_FMT_CFG_MAX_ENTRIES; ++i) {
    int written = snprintf(entries + len, capacity - len, "seta k%zu 1\n", i);
    CHECK(written > 0 && (size_t)written < capacity - len);
    len += (size_t)written;
  }
  memcpy(entries + len, overwrite, sizeof(overwrite) - 1u);
  size_t overwrite_len = len + sizeof(overwrite) - 1u;
  CHECK(tod_fmt_probe(entries, overwrite_len) == TOD_FMT_SETA_CFG);
  CHECK(tod_fmt_cfg_parse(&cfg, (const uint8_t *)entries, overwrite_len));
  const char *k0 = tod_fmt_cfg_get(&cfg, "k0");
  CHECK(k0 && strcmp(k0, "2") == 0);

  int written = snprintf(entries + len, capacity - len, "seta k%zu 1\n",
                         (size_t)TOD_FMT_CFG_MAX_ENTRIES);
  CHECK(written > 0 && (size_t)written < capacity - len);
  len += (size_t)written;
  CHECK(tod_fmt_probe(entries, len) == TOD_FMT_UNKNOWN);
  CHECK(!tod_fmt_cfg_parse(&cfg, (const uint8_t *)entries, len));
  k0 = tod_fmt_cfg_get(&cfg, "k0");
  CHECK(k0 && strcmp(k0, "2") == 0);
  free(entries);

  size_t oversize = TOD_FMT_CFG_MAX_FILE_BYTES + 1u;
  uint8_t *big = malloc(oversize);
  CHECK(big != NULL);
  memset(big, ' ', oversize);
  memcpy(big, "seta a 1\n", sizeof("seta a 1\n") - 1u);
  CHECK(tod_fmt_probe(big, oversize) == TOD_FMT_UNKNOWN);
  CHECK(!tod_fmt_cfg_parse(&cfg, big, oversize));
  k0 = tod_fmt_cfg_get(&cfg, "k0");
  CHECK(k0 && strcmp(k0, "2") == 0);
  free(big);

  static const char trailing_comment_cfg[] =
    "seta \"k1\" \"v1\" // trailing\n"
    "seta k2 v2 # hash\n"
    "seta k3 v3 ; semi\n"
    "seta \"k4\" \"v4\"//tight\n"
    "setr \"r\" \"1\" // c\n"
    "Bind \"1\" \"A\" // c\n"
    "exec \"config\\\\options.cfg\" // c\n";
  CHECK(tod_fmt_probe(trailing_comment_cfg,
                      sizeof(trailing_comment_cfg) - 1u) == TOD_FMT_SETA_CFG);
  CHECK(tod_fmt_cfg_parse(&cfg, (const uint8_t *)trailing_comment_cfg,
                         sizeof(trailing_comment_cfg) - 1u));
  CHECK(tod_fmt_cfg_get(&cfg, "k1") && strcmp(tod_fmt_cfg_get(&cfg, "k1"), "v1") == 0);
  CHECK(tod_fmt_cfg_get(&cfg, "k2") && strcmp(tod_fmt_cfg_get(&cfg, "k2"), "v2") == 0);
  CHECK(tod_fmt_cfg_get(&cfg, "k3") && strcmp(tod_fmt_cfg_get(&cfg, "k3"), "v3") == 0);
  CHECK(tod_fmt_cfg_get(&cfg, "k4") && strcmp(tod_fmt_cfg_get(&cfg, "k4"), "v4") == 0);
  static const char bad_trailing_cfg[] = "seta \"k\" \"v\" extra\n";
  CHECK(tod_fmt_probe(bad_trailing_cfg, sizeof(bad_trailing_cfg) - 1u) ==
        TOD_FMT_UNKNOWN);
  CHECK(!tod_fmt_cfg_parse(&cfg, (const uint8_t *)bad_trailing_cfg,
                           sizeof(bad_trailing_cfg) - 1u));

  static const char quoted_comment_cfg[] =
    "seta k \"//literal\"\n"
    "seta h \"#hash\"\n"
    "seta s \"a;b\"\n"
    "seta u val//tail\n";
  CHECK(tod_fmt_probe(quoted_comment_cfg, sizeof(quoted_comment_cfg) - 1u) ==
        TOD_FMT_SETA_CFG);
  CHECK(tod_fmt_cfg_parse(&cfg, (const uint8_t *)quoted_comment_cfg,
                         sizeof(quoted_comment_cfg) - 1u));
  CHECK(tod_fmt_cfg_get(&cfg, "k") &&
        strcmp(tod_fmt_cfg_get(&cfg, "k"), "//literal") == 0);
  CHECK(tod_fmt_cfg_get(&cfg, "h") &&
        strcmp(tod_fmt_cfg_get(&cfg, "h"), "#hash") == 0);
  CHECK(tod_fmt_cfg_get(&cfg, "s") &&
        strcmp(tod_fmt_cfg_get(&cfg, "s"), "a;b") == 0);
  CHECK(tod_fmt_cfg_get(&cfg, "u") &&
        strcmp(tod_fmt_cfg_get(&cfg, "u"), "val") == 0);

  size_t big_u16_len = (size_t)TOD_LOT_MAX_DECOMP_BYTES + 2u;
  uint8_t *big_u16 = malloc(big_u16_len);
  CHECK(big_u16 != NULL);
  big_u16[0] = 0xff;
  big_u16[1] = 0xfe;
  for (size_t i = 2; i < big_u16_len; i += 2u) {
    big_u16[i] = ' ';
    big_u16[i + 1u] = 0x00;
  }
  static const uint8_t u16_root[] = {'<', 0, 'r', 0, '/', 0, '>', 0};
  memcpy(big_u16 + 2u, u16_root, sizeof(u16_root));
  CHECK(tod_fmt_probe(big_u16, big_u16_len) == TOD_FMT_XML);
  free(big_u16);

  static const char slash_cfg[] = "seta \"a/b\" \"1\"\nseta \"a\\b\" \"2\"\n";
  CHECK(tod_fmt_probe(slash_cfg, sizeof(slash_cfg) - 1u) == TOD_FMT_SETA_CFG);
  CHECK(tod_fmt_cfg_parse(&cfg, (const uint8_t *)slash_cfg, sizeof(slash_cfg) - 1u));
  CHECK(tod_fmt_cfg_get(&cfg, "a/b") && strcmp(tod_fmt_cfg_get(&cfg, "a/b"), "1") == 0);
  CHECK(tod_fmt_cfg_get(&cfg, "a\\b") && strcmp(tod_fmt_cfg_get(&cfg, "a\\b"), "2") == 0);

  enum { prefix_len = 56, key_count = 512, update_count = 2000 };
  char prefix[prefix_len + 1];
  memset(prefix, 'p', prefix_len);
  prefix[prefix_len] = '\0';
  char last_key[prefix_len + sizeof("_511")];
  snprintf(last_key, sizeof(last_key), "%s_%03u", prefix, (unsigned)(key_count - 1));

  size_t shared_capacity = TOD_FMT_CFG_MAX_FILE_BYTES;
  char *shared_cfg = malloc(shared_capacity);
  CHECK(shared_cfg != NULL);
  size_t shared_len = 0;
  for (unsigned i = 0; i < key_count + update_count; ++i) {
    size_t remaining = shared_capacity - shared_len;
    int count;
    if (i < key_count)
      count = snprintf(shared_cfg + shared_len, remaining, "seta %s_%03u 1\n", prefix, i);
    else if (i == key_count + update_count - 1u)
      count = snprintf(shared_cfg + shared_len, remaining, "SETA %s \"final_value\"\n", last_key);
    else
      count = snprintf(shared_cfg + shared_len, remaining, "seta %s 2\n", last_key);
    if (count < 0 || (size_t)count >= remaining) {
      free(shared_cfg);
      CHECK(count >= 0 && (size_t)count < remaining);
    }
    shared_len += (size_t)count;
  }
  tod_fmt_kind shared_kind = tod_fmt_probe(shared_cfg, shared_len);
  bool shared_parsed = tod_fmt_cfg_parse(&cfg, (const uint8_t *)shared_cfg, shared_len);
  free(shared_cfg);
  CHECK(shared_kind == TOD_FMT_SETA_CFG);
  CHECK(shared_parsed);
  const char *last_value = tod_fmt_cfg_get(&cfg, last_key);
  CHECK(last_value && strcmp(last_value, "final_value") == 0);

  tod_fmt_cfg_free(&cfg);
  return 0;
}

int main(int argc, char **argv)
{
  test_state s = {
    .base = {.tag = "base"},
    .patch = {.tag = "patch"},
    .scratch = {.tag = "scratch"}
  };

  tod_fmt_cfg_init(&s.cfg);
  bool portable = argc > 1 && strcmp(argv[1], "--portable") == 0;

  int failed = test_sha256(&s);
  failed |= test_fmt_probe();
  if (!portable) {
    failed |= test_base_and_overlay(&s) || test_overlay_conflicts(&s) ||
              test_invalid_paths_and_aliases(&s) || test_variant_b(&s) ||
              test_verified_lot(&s) || test_compressed_blocks(&s, true) ||
              test_compressed_blocks(&s, false) ||
              test_missing_entry_terminator(&s) ||
              test_zero_length_compressed(&s) ||
              test_missing_index_terminator(&s) ||
              test_long_nested_path(&s) || test_malformed(&s);
  }
  int cleanup_failed = cleanup(&s);
  return failed || cleanup_failed;
}
