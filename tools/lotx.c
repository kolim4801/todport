#define _GNU_SOURCE
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "core/sha256.h"
#include "fmt/fmt.h"
#include "fmt/xml_bin.h"
#include "fmt/s8.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static bool print_sanitized(FILE *stream, const char *s) {
  const unsigned char *p = (const unsigned char *)s;
  while (*p) {
    unsigned byte = *p;
    if (byte >= 0x20 && byte <= 0x7E) {
      if (fputc(*p++, stream) == EOF) return false;
      continue;
    }

    uint32_t scalar = 0, minimum = 0;
    size_t length = 0;
    if (byte >= 0xC2 && byte <= 0xDF) {
      length = 2;
      scalar = byte & 0x1F;
      minimum = 0x80;
    } else if (byte >= 0xE0 && byte <= 0xEF) {
      length = 3;
      scalar = byte & 0x0F;
      minimum = 0x800;
    } else if (byte >= 0xF0 && byte <= 0xF4) {
      length = 4;
      scalar = byte & 0x07;
      minimum = 0x10000;
    }

    size_t i = 1;
    for (; i < length && (p[i] & 0xC0) == 0x80; ++i)
      scalar = (scalar << 6) | (p[i] & 0x3F);
    if (i != length || scalar < minimum || scalar > 0x10FFFF ||
        (scalar >= 0xD800 && scalar <= 0xDFFF)) {
      if (fprintf(stream, "\\x%02X", byte) < 0) return false;
      ++p;
      continue;
    }

    if ((scalar >= 0x80 && scalar <= 0x9F) || scalar == 0x061C ||
        (scalar >= 0x200E && scalar <= 0x200F) ||
        (scalar >= 0x2028 && scalar <= 0x202E) ||
        (scalar >= 0x2066 && scalar <= 0x2069)) {
      if (fprintf(stream, "\\u%04" PRIX32, scalar) < 0) return false;
    } else if (fwrite(p, 1, length, stream) != length) {
      return false;
    }
    p += length;
  }
  return true;
}

static int fail(const char *path, const char *reason) {
  if (print_sanitized(stderr, path)) fprintf(stderr, ": %s\n", reason);
  return EXIT_FAILURE;
}

typedef struct {
  uint32_t offset, size;
  bool raw;
  size_t index;
} verify_item;

static int compare_verify_items(const void *left, const void *right) {
  const verify_item *a = left, *b = right;
  if (a->offset != b->offset) return a->offset < b->offset ? -1 : 1;
  if (a->raw != b->raw) return a->raw ? 1 : -1;
  if (a->size != b->size) return a->size > b->size ? -1 : 1;
  if (a->index != b->index) return a->index < b->index ? -1 : 1;
  return 0;
}

static int verify_payloads(const tod_lot *lot, const char *path) {
  const uint32_t skip_flags = TOD_LOT_FLAG_DELETED | TOD_LOT_FLAG_NO_PAYLOAD;
  size_t count = tod_lot_count(lot), skipped = 0, used = 0, aliased = 0;
  uintmax_t bytes = 0;
  tod_lot_entry entry;
  for (size_t i = 0; i < count; ++i) {
    if (!tod_lot_entry_at(lot, i, &entry))
      return fail(path, tod_lot_status_str(TOD_LOT_ERR_FORMAT));
    skipped += (entry.flags & skip_flags) != 0;
  }

  size_t payloads = count - skipped;
  verify_item *items = NULL;
  if (payloads) {
    if (payloads > SIZE_MAX / sizeof(*items))
      return fail(path, tod_lot_status_str(TOD_LOT_ERR_LIMIT));
    items = malloc(payloads * sizeof(*items));
    if (!items) return fail(path, tod_lot_status_str(TOD_LOT_ERR_NOMEM));
    for (size_t i = 0; i < count; ++i) {
      if (!tod_lot_entry_at(lot, i, &entry)) {
        free(items);
        return fail(path, tod_lot_status_str(TOD_LOT_ERR_FORMAT));
      }
      if (entry.flags & skip_flags) continue;
      items[used++] = (verify_item){entry.offset, entry.size,
                                   (entry.flags & TOD_LOT_FLAG_RAW) != 0, i};
    }
    qsort(items, used, sizeof(*items), compare_verify_items);
  }

  tod_lot_status status = TOD_LOT_OK;
  const char *error_path = path;
  const verify_item *prev = NULL;
  for (size_t i = 0; i < used; ++i) {
    const verify_item *cur = &items[i];
    bool empty_raw = cur->raw && cur->size == 0;
    bool collision = !empty_raw && prev && prev->offset == cur->offset;
    if (collision && prev->raw == cur->raw && cur->size == prev->size) {
      ++aliased;
      continue;
    }
    if (!tod_lot_entry_at(lot, cur->index, &entry)) {
      status = TOD_LOT_ERR_FORMAT;
      break;
    }
    error_path = entry.path;
    if (collision) {
      status = TOD_LOT_ERR_CORRUPT_DATA;
      break;
    }
    uint8_t *buf;
    size_t size;
    size_t max_bytes = cur->raw ? TOD_LOT_MAX_RAW_BYTES : TOD_LOT_MAX_DECOMP_BYTES;
    status = tod_lot_read_entry(lot, &entry, max_bytes, &buf, &size);
    if (status != TOD_LOT_OK) break;
    free(buf);
    if (size != cur->size) {
      status = TOD_LOT_ERR_CORRUPT_DATA;
      break;
    }
    if (!empty_raw) prev = cur;
    bytes += size;
  }
  free(items);
  if (status != TOD_LOT_OK) return fail(error_path, tod_lot_status_str(status));
  printf("verified %zu unique payloads, %zu aliased, %" PRIuMAX " bytes (%zu skipped)\n",
         used - aliased, aliased, bytes, skipped);
  return EXIT_SUCCESS;
}

static bool has_suffix_ci(const char *path, const char *suffix) {
  size_t len = strlen(path), suffix_len = strlen(suffix);
  if (len < suffix_len) return false;
  path += len - suffix_len;
  for (size_t i = 0; i < suffix_len; ++i) {
    unsigned char ch = (unsigned char)path[i];
    if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    if (ch != (unsigned char)suffix[i]) return false;
  }
  return true;
}

static int verify_xmlbin(const tod_lot *lot, const char *path) {
  const uint32_t skip_flags = TOD_LOT_FLAG_DELETED | TOD_LOT_FLAG_NO_PAYLOAD;
  size_t count = tod_lot_count(lot), verified = 0, ansi = 0, utf16le = 0, nodes = 0;
  for (size_t i = 0; i < count; ++i) {
    tod_lot_entry entry;
    if (!tod_lot_entry_at(lot, i, &entry))
      return fail(path, tod_lot_status_str(TOD_LOT_ERR_FORMAT));
    if ((entry.flags & skip_flags) || !has_suffix_ci(entry.path, ".xml.bin")) continue;

    uint8_t *buf;
    size_t size;
    tod_lot_status read_status =
        tod_lot_read_entry(lot, &entry, TOD_XML_BIN_MAX_WIRE_BYTES, &buf, &size);
    if (read_status != TOD_LOT_OK) return fail(entry.path, tod_lot_status_str(read_status));

    tod_xml_doc *doc = NULL;
    tod_xml_bin_status status = tod_xml_bin_parse(buf, size, &doc);
    free(buf);
    size_t node_count = status == TOD_XML_BIN_OK ? tod_xml_doc_node_count(doc) : 0;
    if (!node_count) {
      if (doc) tod_xml_doc_free(doc);
      return fail(entry.path, tod_xml_bin_status_str(
          status == TOD_XML_BIN_OK ? TOD_XML_BIN_ERR_FORMAT : status));
    }
    tod_xml_bin_encoding encoding = tod_xml_doc_encoding(doc);
    tod_xml_doc_free(doc);
    ++verified;
    ansi += encoding == TOD_XML_BIN_ENC_ANSI;
    utf16le += encoding == TOD_XML_BIN_ENC_UTF16LE;
    nodes += node_count;
  }
  if (verified == 0) return fail(path, "no .xml.bin entries found");
  if (printf("verified %zu xml.bin entries (%zu ansi, %zu utf16le, %zu nodes)\n",
             verified, ansi, utf16le, nodes) < 0 ||
      fflush(stdout) != 0)
    return fail("stdout", errno ? strerror(errno) : "write error");
  return EXIT_SUCCESS;
}

static int verify_s8(const tod_lot *lot, const char *path) {
  const uint32_t skip_flags = TOD_LOT_FLAG_DELETED | TOD_LOT_FLAG_NO_PAYLOAD;
  size_t count = tod_lot_count(lot), verified = 0, frames = 0, palettes = 0;
  size_t mode0 = 0, mode1 = 0, mode4 = 0;
  for (size_t i = 0; i < count; ++i) {
    tod_lot_entry entry;
    if (!tod_lot_entry_at(lot, i, &entry))
      return fail(path, tod_lot_status_str(TOD_LOT_ERR_FORMAT));
    if ((entry.flags & skip_flags) || !has_suffix_ci(entry.path, ".s8")) continue;

    uint8_t *buf;
    size_t size;
    tod_lot_status read_status =
        tod_lot_read_entry(lot, &entry, TOD_S8_MAX_FILE_BYTES, &buf, &size);
    if (read_status != TOD_LOT_OK) return fail(entry.path, tod_lot_status_str(read_status));

    tod_s8 *s8;
    tod_s8_status st = tod_s8_open(buf, size, &s8);
    free(buf);
    if (st != TOD_S8_OK) return fail(entry.path, tod_s8_status_str(st));

    st = tod_s8_validate_all(s8);
    if (st != TOD_S8_OK) {
      tod_s8_free(s8);
      return fail(entry.path, tod_s8_status_str(st));
    }

    uint16_t frame_count = tod_s8_frame_count(s8);
    ++verified;
    frames += frame_count;
    palettes += tod_s8_palette_count(s8);
    for (uint16_t frame = 0; frame < frame_count; ++frame) {
      tod_s8_frame_info info;
      if (!tod_s8_frame_info_get(s8, frame, &info)) {
        tod_s8_free(s8);
        return fail(entry.path, tod_s8_status_str(TOD_S8_ERR_FORMAT));
      }
      mode0 += info.mode == TOD_S8_MODE_RLE_ALPHA;
      mode1 += info.mode == TOD_S8_MODE_RLE_REPEAT;
      mode4 += info.mode == TOD_S8_MODE_ALPHA_SPANS;
    }
    tod_s8_free(s8);
  }
  if (verified == 0) return fail(path, "no .s8 entries found");
  if (printf("verified %zu s8 entries (%zu frames, %zu palettes, mode0=%zu mode1=%zu mode4=%zu)\n",
             verified, frames, palettes, mode0, mode1, mode4) < 0 ||
      fflush(stdout) != 0)
    return fail("stdout", errno ? strerror(errno) : "write error");
  return EXIT_SUCCESS;
}

static int inspect(const tod_lot *lot, const char *path, const char *mode) {
  if (strcmp(mode, "--verify-s8") == 0) return verify_s8(lot, path);
  if (strcmp(mode, "--verify-xmlbin") == 0) return verify_xmlbin(lot, path);
  bool info = strcmp(mode, "--info") == 0, list = strcmp(mode, "--list") == 0;
  if (!info && !list) return verify_payloads(lot, path);
  size_t count = tod_lot_count(lot), raw = 0, deleted = 0, empty = 0;
  for (size_t i = 0; i < count; ++i) {
    tod_lot_entry entry;
    if (!tod_lot_entry_at(lot, i, &entry))
      return fail(path, tod_lot_status_str(TOD_LOT_ERR_FORMAT));
    if (info) {
      raw += (entry.flags & TOD_LOT_FLAG_RAW) != 0;
      deleted += (entry.flags & TOD_LOT_FLAG_DELETED) != 0;
      empty += (entry.flags & TOD_LOT_FLAG_NO_PAYLOAD) != 0;
    } else {
      if (printf("%" PRIu32 "\t0x%" PRIX32 "\t0x%" PRIX32 "\t",
                 entry.size, entry.flags, entry.offset) < 0 ||
          !print_sanitized(stdout, entry.path) || putchar('\n') == EOF)
        return fail("stdout", strerror(errno));
    }
  }
  if (info) {
    tod_lot_info meta;
    if (!tod_lot_info_get(lot, &meta))
      return fail(path, tod_lot_status_str(TOD_LOT_ERR_FORMAT));
    printf("file_size=%" PRIu64 "\nindex_size=%" PRIu32 "\nindex_offset=%" PRIu64
           "\nversion=%" PRIu32 "\narchive_flags=0x%" PRIX32
           "\nencrypted=%s\ninitial_key=0x%08" PRIX32
           "\nentry_count=%zu\nraw=%zu\ndeleted=%zu\nno_payload=%zu\n",
           meta.file_size, meta.index_size, meta.index_offset, meta.version,
           meta.archive_flags, meta.encrypted ? "yes" : "no", meta.initial_key,
           meta.entry_count, raw, deleted, empty);
  }
  return EXIT_SUCCESS;
}

static bool is_trusted_dir_fd(int fd) {
  struct stat st;
  if (fstat(fd, &st) < 0 || !S_ISDIR(st.st_mode)) return false;
  uid_t euid = geteuid();
  if (st.st_uid != euid && st.st_uid != 0) return false;
  return (st.st_mode & 0022) == 0 || (st.st_mode & S_ISVTX) != 0;
}

static int open_output_parent(const char *out, const char **leaf) {
  const char *slash = strrchr(out, '/');
  *leaf = slash ? slash + 1 : out;
  if (!**leaf || !strcmp(*leaf, ".") || !strcmp(*leaf, "..")) {
    errno = EINVAL;
    return -1;
  }

  char resolved[PATH_MAX];
  if (out[0] != '/') {
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof(cwd))) return -1;
    int len = snprintf(resolved, sizeof(resolved), "%s/%s", cwd, out);
    if (len < 0 || (size_t)len >= sizeof(resolved)) {
      errno = ENAMETOOLONG;
      return -1;
    }
  } else {
    size_t len = strlen(out);
    if (len >= sizeof(resolved)) {
      errno = ENAMETOOLONG;
      return -1;
    }
    memcpy(resolved, out, len + 1);
  }

  int dirfd = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (dirfd < 0) return -1;
  if (!is_trusted_dir_fd(dirfd)) {
    close(dirfd);
    errno = EACCES;
    return -1;
  }

  for (const char *part = resolved; (slash = strchr(part, '/')); part = slash + 1) {
    size_t len = (size_t)(slash - part);
    if (!len || (len == 1 && part[0] == '.')) continue;

    char seg[NAME_MAX + 1];
    int next = -1;
    if (len > NAME_MAX) {
      errno = ENAMETOOLONG;
    } else if (len == 2 && part[0] == '.' && part[1] == '.') {
      errno = EINVAL;
    } else {
      memcpy(seg, part, len);
      seg[len] = '\0';
      next = openat(dirfd, seg, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    }
    int error = next < 0 ? errno : 0;
    close(dirfd);
    dirfd = next;
    if (dirfd < 0) {
      errno = error;
      return -1;
    }
    if (!is_trusted_dir_fd(dirfd)) {
      close(dirfd);
      errno = EACCES;
      return -1;
    }
  }
  return dirfd;
}

static int write_and_sync(int fd, const uint8_t *buf, size_t size) {
  for (size_t pos = 0; pos < size;) {
    ssize_t n = write(fd, buf + pos, size - pos);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return n < 0 ? errno : EIO;
    pos += (size_t)n;
  }
  while (fsync(fd) < 0) {
    if (errno != EINTR) return errno;
  }
  return 0;
}

static bool sync_dir(int dirfd, int *out_err) {
  int result;
  do {
    result = fsync(dirfd);
  } while (result < 0 && errno == EINTR);
  if (result == 0) return true;
  int err = errno;
  if (err == EINVAL || err == ENOTSUP || err == EROFS) return true;

  *out_err = err;
  return false;
}

static uint64_t random_nonce64(void) {
  uint64_t val;
  int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
  if (fd >= 0) {
    size_t pos = 0;
    while (pos < sizeof(val)) {
      ssize_t n = read(fd, (unsigned char *)&val + pos, sizeof(val) - pos);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) break;
      pos += (size_t)n;
    }
    close(fd);
    if (pos == sizeof(val)) return val;
  }

  static uint64_t counter;
  val = (uint64_t)getpid() ^ (uint64_t)time(NULL) ^ (uint64_t)(uintptr_t)&val;
  counter += UINT64_C(0x9e3779b97f4a7c15);
  val += counter;
  val = (val ^ (val >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
  val = (val ^ (val >> 27)) * UINT64_C(0x94d049bb133111eb);
  return val ^ (val >> 31);
}

static int publish_via_private_dir(int dirfd, const char *leaf,
                                   const uint8_t *buf, size_t size) {
  if (!is_trusted_dir_fd(dirfd)) return EACCES;
  char tmp_dir[64];
  unsigned attempt;
  for (attempt = 0; attempt < 16; ++attempt) {
    snprintf(tmp_dir, sizeof(tmp_dir), ".lotx.%016" PRIx64, random_nonce64());
    mode_t old_mask = umask(0077);
    int mk = mkdirat(dirfd, tmp_dir, 0700);
    int mk_err = mk < 0 ? errno : 0;
    umask(old_mask);
    if (mk == 0) break;
    if (mk_err != EEXIST) return mk_err;
  }
  if (attempt == 16) return EEXIST;

  int tmp_dirfd = openat(dirfd, tmp_dir,
                        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  int error = tmp_dirfd < 0 ? errno : 0;
  bool payload_created = false;
  struct stat st;
  int fd = -1;
  if (tmp_dirfd >= 0) {
    if (fstat(tmp_dirfd, &st) < 0) {
      error = errno;
    } else if (!S_ISDIR(st.st_mode) || st.st_uid != geteuid() ||
               (st.st_mode & 0777) != 0700) {
      error = EACCES;
    } else {
      fd = openat(tmp_dirfd, "payload",
                  O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
      if (fd < 0) {
        error = errno;
      } else {
        payload_created = true;
        error = write_and_sync(fd, buf, size);
        if (!error) {
          if (linkat(tmp_dirfd, "payload", dirfd, leaf, 0) == 0) {
            (void)sync_dir(dirfd, &error);
          } else {
            error = errno;
          }
        }
      }
    }
  }
  if (fd >= 0 && close(fd) < 0 && !error) error = errno;
  if (payload_created && unlinkat(tmp_dirfd, "payload", 0) < 0 &&
      errno != ENOENT && !error)
    error = errno;
  if (tmp_dirfd >= 0 && close(tmp_dirfd) < 0 && !error) error = errno;
  if (unlinkat(dirfd, tmp_dir, AT_REMOVEDIR) < 0 && errno != ENOENT && !error)
    error = errno;
  int cleanup_err = 0;
  if (!sync_dir(dirfd, &cleanup_err) && !error) error = cleanup_err;
  return error;
}

static int extract(const tod_lot *lot, const char *path, const char *out) {
  const tod_lot_entry *entry = tod_lot_find(lot, path);
  if (!entry) return fail(path, tod_lot_status_str(TOD_LOT_ERR_NOT_FOUND));
  uint8_t *buf;
  size_t size;
  size_t max_bytes = (entry->flags & TOD_LOT_FLAG_RAW)
                       ? TOD_LOT_MAX_RAW_BYTES : TOD_LOT_MAX_DECOMP_BYTES;
  tod_lot_status status = tod_lot_read_entry(lot, entry, max_bytes, &buf, &size);
  if (status != TOD_LOT_OK) return fail(path, tod_lot_status_str(status));
  tod_fmt_kind kind = tod_fmt_probe(buf, size);
  const char *leaf;
  int dirfd = open_output_parent(out, &leaf);
  int error = dirfd < 0 ? errno : 0;
  bool published = false;
  if (dirfd >= 0) {
    bool fallback = false;
    int fd = openat(dirfd, ".", O_WRONLY | O_TMPFILE | O_CLOEXEC, 0600);
    if (fd < 0) {
      error = errno;
      fallback = error == EOPNOTSUPP || error == ENOSYS ||
                 error == EISDIR || error == EINVAL || error == EPERM;
    } else {
      error = write_and_sync(fd, buf, size);
      char fd_path[64];
      snprintf(fd_path, sizeof(fd_path), "/proc/self/fd/%d", fd);
      if (!error) {
        if (linkat(AT_FDCWD, fd_path, dirfd, leaf, AT_SYMLINK_FOLLOW) == 0) {
          published = sync_dir(dirfd, &error);
        } else {
          error = errno;
          fallback = error == ENOENT || error == EOPNOTSUPP || error == EXDEV ||
                     error == ENOSYS || error == EACCES || error == EPERM;
        }
      }
      if (close(fd) < 0 && !error) error = errno;
    }
    if (!published && fallback) {
      error = publish_via_private_dir(dirfd, leaf, buf, size);
    }
    if (close(dirfd) < 0 && !error) error = errno;
  }
  free(buf);
  if (error) return fail(out, strerror(error));
  if (!print_sanitized(stdout, path) ||
      printf(": %s (%zu bytes) -> ", tod_fmt_kind_name(kind), size) < 0 ||
      !print_sanitized(stdout, out) || putchar('\n') == EOF)
    return fail("stdout", strerror(errno));
  return EXIT_SUCCESS;
}

static const char *const BASE_LOTS[] = {
  "LoadSequence.lot",
  "Config.lot",
  "Base.lot",
  "Characters.lot",
  "Samurai.lot",
  "Stream.lot",
  "Quests.lot",
  "World.lot",
  "Patch2.lot"
};

static int mount(tod_vfs *vfs, const char *path, const char *sha) {
  tod_vfs_status status = tod_vfs_mount_lot(vfs, path, sha);
  return status == TOD_VFS_OK ? EXIT_SUCCESS : fail(path, tod_vfs_status_str(status));
}

static int mount_base(tod_vfs *vfs, const char *dir) {
  for (size_t i = 0; i < sizeof(BASE_LOTS) / sizeof(BASE_LOTS[0]); ++i) {
    char path[PATH_MAX];
    int len = snprintf(path, sizeof(path), "%s/%s", dir, BASE_LOTS[i]);
    if (len < 0 || (size_t)len >= sizeof(path))
      return fail(BASE_LOTS[i], "archive path too long");
    int result = mount(vfs, path, NULL);
    if (result != EXIT_SUCCESS) return result;
  }
  return EXIT_SUCCESS;
}

static int probe(tod_vfs *vfs) {
  const struct {
    const char *path;
    tod_fmt_kind kind;
    bool required;
  } samples[] = {
    {"Config/default.cfg", TOD_FMT_SETA_CFG, true},
    {"Config/options.cfg", TOD_FMT_SETA_CFG, true},
    {"Fonts/PAL_Grayscale.s8", TOD_FMT_SPR8_V31, true},
    {"LoadSequence/LoadSequenceStrings.xml.bin", TOD_FMT_XML_BIN, false},
    {"Config/Strings/StringTable.xml.bin", TOD_FMT_XML_BIN, false}
  };
  if (printf("layers=%zu visible=%zu\n", tod_vfs_layer_count(vfs), tod_vfs_count(vfs)) < 0)
    return fail("stdout", strerror(errno));
  for (size_t i = 0; i < sizeof(samples) / sizeof(*samples); ++i) {
    const char *path = samples[i].path;
    size_t max_bytes = TOD_LOT_MAX_DECOMP_BYTES;
    if (samples[i].kind == TOD_FMT_SETA_CFG)
      max_bytes = TOD_FMT_CFG_MAX_FILE_BYTES;
    else if (samples[i].kind == TOD_FMT_XML_BIN)
      max_bytes = TOD_XML_BIN_MAX_WIRE_BYTES;
    else if (samples[i].kind == TOD_FMT_SPR8_V31)
      max_bytes = TOD_S8_MAX_FILE_BYTES;
    uint8_t *buf;
    size_t size;
    tod_vfs_status status = tod_vfs_read_all(vfs, path, max_bytes, &buf, &size);
    if (status == TOD_VFS_ERR_NOT_FOUND && !samples[i].required) continue;
    if (status != TOD_VFS_OK) return fail(path, tod_vfs_status_str(status));
    if (samples[i].kind == TOD_FMT_XML_BIN) {
      tod_xml_doc *doc = NULL;
      tod_xml_bin_status xml_status = tod_xml_bin_parse(buf, size, &doc);
      free(buf);
      size_t count = xml_status == TOD_XML_BIN_OK ? tod_xml_doc_node_count(doc) : 0;
      if (doc) tod_xml_doc_free(doc);
      if (xml_status != TOD_XML_BIN_OK) return fail(path, tod_xml_bin_status_str(xml_status));
      if (!count) return fail(path, "xml.bin has no nodes");
      if (!print_sanitized(stdout, path) ||
          printf(": %s (%zu bytes)\n", tod_fmt_kind_name(TOD_FMT_XML_BIN), size) < 0 ||
          !print_sanitized(stdout, path) || printf(": %zu nodes\n", count) < 0)
        return fail("stdout", strerror(errno));
      continue;
    }
    tod_fmt_kind kind = tod_fmt_probe(buf, size);
    if (kind != samples[i].kind) {
      free(buf);
      return fail(path, "unexpected format");
    }
    if (!print_sanitized(stdout, path) ||
        printf(": %s (%zu bytes)\n", tod_fmt_kind_name(kind), size) < 0) {
      int print_error = errno;
      free(buf);
      return fail("stdout", strerror(print_error));
    }
    if (kind == TOD_FMT_SETA_CFG) {
      tod_fmt_cfg cfg;
      tod_fmt_cfg_init(&cfg);
      bool loaded = tod_fmt_cfg_parse(&cfg, buf, size);
      free(buf);
      size_t count = cfg.count;
      tod_fmt_cfg_free(&cfg);
      if (!loaded) return fail(path, "could not load config");
      if (!count) return fail(path, "config has no seta entries");
      if (!print_sanitized(stdout, path) || printf(": %zu seta entries\n", count) < 0)
        return fail("stdout", strerror(errno));
    } else if (kind == TOD_FMT_SPR8_V31) {
      tod_s8 *s8;
      tod_s8_status st = tod_s8_open(buf, size, &s8);
      free(buf);
      if (st != TOD_S8_OK) return fail(path, tod_s8_status_str(st));

      st = tod_s8_validate_all(s8);
      if (st != TOD_S8_OK) {
        tod_s8_free(s8);
        return fail(path, tod_s8_status_str(st));
      }
      unsigned frames = tod_s8_frame_count(s8), palettes = tod_s8_palette_count(s8);
      tod_s8_free(s8);
      if (frames == 0) return fail(path, "s8 has no frames");
      if (!print_sanitized(stdout, path) ||
          printf(": %u frames, %u palettes\n", frames, palettes) < 0)
        return fail("stdout", strerror(errno));
    } else {
      free(buf);
    }
  }
  return EXIT_SUCCESS;
}

int main(int argc, char **argv) {
  bool extraction = argc == 6 && !strcmp(argv[1], "--extract") && !strcmp(argv[4], "--out");
  bool verify_sha = argc == 5 && !strcmp(argv[1], "--verify") && !strcmp(argv[3], "--sha256");
  int result;
  if (argc >= 3 && !strcmp(argv[1], "--probe-vfs") &&
      (argc == 3 || (argc == 7 && !strcmp(argv[3], "--patch3") &&
                     !strcmp(argv[5], "--sha256")))) {
    tod_vfs *vfs;
    tod_vfs_status status = tod_vfs_init(&vfs);
    if (status != TOD_VFS_OK) return fail(argv[2], tod_vfs_status_str(status));
    result = mount_base(vfs, argv[2]);
    if (!result) result = probe(vfs);
    if (!result && argc == 7) {
      result = mount(vfs, argv[4], argv[6]);
      if (!result) result = probe(vfs);
    }
    tod_vfs_shutdown(vfs);
  } else if (extraction || verify_sha ||
             (argc == 3 && (!strcmp(argv[1], "--info") ||
                            !strcmp(argv[1], "--list") || !strcmp(argv[1], "--verify") ||
                            !strcmp(argv[1], "--verify-s8") ||
                            !strcmp(argv[1], "--verify-xmlbin")))) {
    tod_lot *lot;
    uint8_t expected[32];
    if (verify_sha && !tod_sha256_parse_hex(argv[4], expected))
      return fail(argv[4], "invalid sha256");
    tod_lot_status status = verify_sha ? tod_lot_open_verified(argv[2], expected, &lot)
                                      : tod_lot_open(argv[2], &lot);
    if (status != TOD_LOT_OK) return fail(argv[2], tod_lot_status_str(status));
    result = extraction ? extract(lot, argv[3], argv[5]) : inspect(lot, argv[2], argv[1]);
    tod_lot_close(lot);
  } else {
    fputs("usage: lotx (--info|--list|--verify-s8|--verify-xmlbin) <lot>\n"
          "       lotx --verify <lot> [--sha256 <hex>]\n"
          "       lotx --extract <lot> <entry> --out <file>\n"
          "       lotx --probe-vfs <dir> [--patch3 <lot> --sha256 <hex>]\n", stderr);
    return EXIT_FAILURE;
  }
  if (result == EXIT_SUCCESS && (fflush(stdout) != 0 || ferror(stdout)))
    result = fail("stdout", errno ? strerror(errno) : "write error");
  return result;
}
