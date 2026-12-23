/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/fmt.h"
#include "fmt/xml_bin.h"
#include "platform/platform.h"
#include "vfs/lot.h"
#include "vfs/vfs.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

typedef struct xbuf { uint8_t *data; size_t len, cap; } xbuf;

static void xbuf_free(xbuf *b)
{
    free(b->data);
    *b = (xbuf){0};
}

static void xbuf_push(xbuf *b, const uint8_t *raw, size_t n)
{
    if (n == 0)
        return;
    if (n > SIZE_MAX - b->len)
        abort();
    const size_t need = b->len + n;
    if (need > b->cap) {
        size_t cap = b->cap ? b->cap : 64u;
        while (cap < need)
            cap = cap <= SIZE_MAX / 2u ? cap * 2u : need;
        uint8_t *data = realloc(b->data, cap);
        if (!data)
            abort();
        b->data = data;
        b->cap = cap;
    }
    memcpy(b->data + b->len, raw, n);
    b->len = need;
}

static void xbuf_u8(xbuf *b, uint8_t v) { xbuf_push(b, &v, 1); }

static void xbuf_u16le(xbuf *b, uint16_t v)
{
    const uint8_t raw[] = {(uint8_t)v, (uint8_t)(v >> 8)};
    xbuf_push(b, raw, sizeof raw);
}

static void xbuf_u32le(xbuf *b, uint32_t v)
{
    xbuf_u16le(b, (uint16_t)v);
    xbuf_u16le(b, (uint16_t)(v >> 16));
}

static void xbuf_str(xbuf *b, const uint8_t *raw, size_t blen)
{
    if (blen > UINT16_MAX)
        abort();
    if (blen < 255u) {
        xbuf_u8(b, (uint8_t)blen);
    } else {
        xbuf_u8(b, 0xff);
        xbuf_u16le(b, (uint16_t)blen);
    }
    xbuf_push(b, raw, blen);
}

static void xbuf_wrap_store(xbuf *out, const uint8_t *payload, size_t len, bool utf16)
{
    out->len = 0;
    if (utf16)
        xbuf_u32le(out, 0);
    while (len != 0) {
        const size_t chunk = len <= 65536u ? len : 65536u;
        const uint32_t last = (uint32_t)(chunk - 1u);
        if (chunk <= 256u) {
            xbuf_u8(out, 0x81);
            xbuf_u16le(out, (uint16_t)((last << 8) | last));
        } else {
            xbuf_u8(out, 0x01);
            xbuf_u32le(out, (last << 16) | last);
        }
        xbuf_push(out, payload, chunk);
        payload += chunk;
        len -= chunk;
    }
    xbuf_u8(out, 0);
}

static void xbuf_wrap_lzo_literals(xbuf *out, const uint8_t *payload, size_t n)
{
    if (n < 1u || n > 238u)
        abort();
    const uint32_t comp = (uint32_t)n + 4u;
    const uint32_t last = (uint32_t)n - 1u;
    const uint8_t end[] = {0x11, 0, 0, 0};
    out->len = 0;
    if (comp <= 256u && n <= 256u) {
        xbuf_u8(out, 0x84);
        xbuf_u16le(out, (uint16_t)(((comp - 1u) << 8) | last));
    } else {
        xbuf_u8(out, 0x04);
        xbuf_u32le(out, ((comp - 1u) << 16) | last);
    }
    xbuf_u8(out, (uint8_t)(n + 0x11u));
    xbuf_push(out, payload, n);
    xbuf_push(out, end, sizeof end);
}

static int test_block_stream_direct(void)
{
    uint8_t history[65536] = {0};
    const uint8_t lzo[] = {0x12, '!', 0x14, 0x14, 0, 0x11, 0, 0};
    const uint8_t empty[] = {0};
    const uint8_t trailing[] = {0, 1};
    const uint8_t codecs[] = {0x02, 0x03};
    xbuf wire = {0};
    xbuf payload = {0};
    uint8_t *out = NULL;
    size_t out_len = 0;
    size_t total_decomp = 0;
    tod_lot_stream *stream = NULL;

    memcpy(history + sizeof history + 1u - 0x4005u, "WUDANG", 6);
    xbuf_wrap_store(&wire, history, sizeof history, false);
    --wire.len;
    xbuf_u8(&wire, 0x84);
    xbuf_u16le(&wire, (uint16_t)(((sizeof lzo - 1u) << 8) | (7u - 1u)));
    xbuf_push(&wire, lzo, sizeof lzo);
    xbuf_u8(&wire, 0);
    CHECK(tod_lot_probe_block_stream(wire.data, wire.len, 65543u, 65543u, &total_decomp));
    CHECK(total_decomp == 65543u);
    CHECK(tod_lot_decode_block_stream(wire.data, wire.len, 65543u, &out, &out_len) == TOD_LOT_OK);
    CHECK(out && out_len == 65543u && memcmp(out + 65536u, "!WUDANG", 7) == 0);
    CHECK(out[out_len] == 0);
    memset(out, 0, out_len);
    CHECK(tod_lot_stream_open(wire.data, wire.len, out_len, &stream) == TOD_LOT_OK);
    CHECK(tod_lot_stream_read(stream, out, 65533u) == TOD_LOT_OK);
    CHECK(tod_lot_stream_read(stream, out + 65533u, 10u) == TOD_LOT_OK);
    CHECK(memcmp(out, history, sizeof history) == 0);
    CHECK(memcmp(out + sizeof history, "!WUDANG", 7) == 0);
    CHECK(tod_lot_stream_finish(stream) == TOD_LOT_OK);
    tod_lot_stream_close(stream);

    xbuf_u8(&wire, 0xff);
    CHECK(tod_lot_stream_open(wire.data, wire.len, out_len, &stream) == TOD_LOT_OK);
    CHECK(tod_lot_stream_read(stream, out, out_len) == TOD_LOT_OK);
    CHECK(tod_lot_stream_finish(stream) == TOD_LOT_ERR_FORMAT);
    tod_lot_stream_close(stream);

    CHECK(tod_lot_stream_open(wire.data, wire.len - 2u, out_len, &stream) == TOD_LOT_OK);
    CHECK(tod_lot_stream_read(stream, out, out_len) == TOD_LOT_OK);
    CHECK(tod_lot_stream_finish(stream) == TOD_LOT_ERR_CORRUPT_DATA);
    tod_lot_stream_close(stream);
    free(out);
    out = NULL;

    xbuf_str(&payload, (const uint8_t *)"abc", 3);
    xbuf_wrap_store(&wire, payload.data, payload.len, false);
    xbuf_free(&payload);
    CHECK(tod_lot_probe_block_stream(wire.data, wire.len, 4u, 4u, &total_decomp));
    CHECK(total_decomp == 4u);
    CHECK(!tod_lot_probe_block_stream(wire.data, wire.len, 5u, 8u, &total_decomp));
    CHECK(!tod_lot_probe_block_stream(wire.data, wire.len, 1u, 3u, &total_decomp));
    CHECK(tod_lot_decode_block_stream(wire.data, wire.len, 4, &out, &out_len) == TOD_LOT_OK);
    CHECK(out && out_len == 4 && memcmp(out, "\003abc", 5) == 0);
    free(out);
    out = NULL;
    CHECK(tod_lot_decode_block_stream(wire.data, wire.len, 3, &out, &out_len) == TOD_LOT_ERR_LIMIT);

    xbuf_wrap_lzo_literals(&wire, (const uint8_t *)"abc", 3);
    CHECK(tod_lot_decode_block_stream(wire.data, wire.len, 3, &out, &out_len) == TOD_LOT_OK);
    CHECK(out && out_len == 3 && memcmp(out, "abc", 4) == 0);
    free(out);
    xbuf_free(&wire);
    out = NULL;

    const uint8_t generic_blobs[][6] = {
        {0x01, 'b', 'l', 'b', 'l', 0},
        {0x04, 'b', 'l', 'o', 'b', 0},
        {0x81, 'b', 'b', 'o', 'b', 0},
        {0x84, 'b', 'l', 'o', 'b', 0},
    };
    for (size_t i = 0; i < sizeof generic_blobs / sizeof generic_blobs[0]; ++i)
        CHECK(!tod_lot_probe_block_stream(generic_blobs[i], sizeof generic_blobs[i],
                                         1u, 65536u, &total_decomp));

    const uint8_t mismatched_store[] = {0x81, 0, 1, 'a', 'b', 0};
    const uint8_t short_then_block[] = {0x81, 0, 0, 'a', 0x81, 0, 0, 'b', 0};
    const uint8_t trailing_block[] = {0x81, 0, 0, 'a', 0, 0xff};
    CHECK(!tod_lot_probe_block_stream(mismatched_store, sizeof mismatched_store,
                                     1u, 8u, &total_decomp));
    CHECK(!tod_lot_probe_block_stream(short_then_block, sizeof short_then_block,
                                     1u, 8u, &total_decomp));
    CHECK(!tod_lot_probe_block_stream(trailing_block, sizeof trailing_block,
                                     1u, 8u, &total_decomp));

    CHECK(tod_lot_decode_block_stream(empty, sizeof empty, 1, &out, &out_len) == TOD_LOT_OK);
    CHECK(out && out_len == 0 && out[0] == 0);
    free(out);
    out = NULL;
    CHECK(tod_lot_decode_block_stream(NULL, sizeof empty, 1, &out, &out_len) == TOD_LOT_ERR_ARG);
    CHECK(tod_lot_decode_block_stream(empty, sizeof empty, 1, NULL, &out_len) == TOD_LOT_ERR_ARG);
    CHECK(tod_lot_decode_block_stream(empty, sizeof empty, 1, &out, NULL) == TOD_LOT_ERR_ARG);
    CHECK(tod_lot_decode_block_stream(empty, 0, 1, &out, &out_len) == TOD_LOT_ERR_FORMAT);
    CHECK(tod_lot_decode_block_stream(trailing, sizeof trailing, 1, &out, &out_len) == TOD_LOT_ERR_FORMAT);
    for (size_t i = 0; i < sizeof codecs; ++i) {
        const uint8_t wire_codec[] = {codecs[i], 0, 0, 0, 0, 0, 0};
        CHECK(tod_lot_decode_block_stream(wire_codec, sizeof wire_codec, 1, &out, &out_len)
              == TOD_LOT_ERR_UNSUPPORTED_CODEC);
    }
    return 0;
}

static void xbuf_wrap_lot(xbuf *out, const char *dir_name, const char *file_name,
                          const uint8_t *payload, size_t payload_len)
{
    const size_t dir_len = strlen(dir_name);
    const size_t file_len = strlen(file_name);
    xbuf index = {0};
    xbuf wire = {0};

    if (dir_len > UINT8_MAX || file_len > UINT8_MAX || payload_len > UINT32_MAX)
        abort();
    xbuf_u32le(&index, 0xbeeffaceu);
    xbuf_u32le(&index, 0);
    xbuf_u32le(&index, 1);
    xbuf_u8(&index, (uint8_t)dir_len);
    xbuf_push(&index, (const uint8_t *)dir_name, dir_len);
    xbuf_u32le(&index, 1);
    xbuf_u8(&index, (uint8_t)file_len);
    xbuf_push(&index, (const uint8_t *)file_name, file_len);
    xbuf_u32le(&index, (uint32_t)payload_len);
    xbuf_u32le(&index, 0);
    xbuf_u32le(&index, TOD_LOT_FLAG_RAW);
    xbuf_u32le(&index, 0);
    xbuf_u32le(&index, 0);
    xbuf_wrap_store(&wire, index.data, index.len, false);

    out->len = 0;
    xbuf_push(out, payload, payload_len);
    xbuf_push(out, wire.data, wire.len);
    xbuf_u32le(out, (uint32_t)wire.len);
    xbuf_free(&wire);
    xbuf_free(&index);
}

static bool make_test_lot(const char *path, const char *dir_name, const char *file_name,
                          const uint8_t *payload, size_t payload_len)
{
    xbuf lot = {0};
    FILE *file = fopen(path, "wbx");
    if (!file)
        return false;

    xbuf_wrap_lot(&lot, dir_name, file_name, payload, payload_len);
    const bool wrote = fwrite(lot.data, 1, lot.len, file) == lot.len;
    const bool closed = fclose(file) == 0;
    xbuf_free(&lot);
    if (!wrote || !closed)
        remove(path);
    return wrote && closed;
}

static int check_typed_literals(void)
{
    const char *const bad_i32[] = {"2147483648", "-2147483649", "12a", "", NULL};
    const char *const bad_u32[] = {"-1", "4294967296", "", NULL};
    const char *const yes[] = {"true", "YES", " 1 "};
    const char *const no[] = {"false", "No", "0"};
    const char *const bad_bool[] = {"maybe", "2", NULL};
    int32_t i;
    uint32_t u;
    bool b;

    CHECK(tod_xml_parse_i32(" -2147483648 ", &i) && i == INT32_MIN);
    CHECK(tod_xml_parse_i32("2147483647", &i) && i == INT32_MAX);
    CHECK(tod_xml_parse_i32("+42", &i) && i == 42);
    for (size_t n = 0; n < sizeof bad_i32 / sizeof *bad_i32; ++n)
        CHECK(!tod_xml_parse_i32(bad_i32[n], &i) && i == 42);

    CHECK(tod_xml_parse_u32("\t4294967295\r\n", &u) && u == UINT32_MAX);
    CHECK(tod_xml_parse_u32("+0", &u) && u == 0);
    u = 42;
    for (size_t n = 0; n < sizeof bad_u32 / sizeof *bad_u32; ++n)
        CHECK(!tod_xml_parse_u32(bad_u32[n], &u) && u == 42);

    for (size_t n = 0; n < sizeof yes / sizeof *yes; ++n) {
        b = false;
        CHECK(tod_xml_parse_bool(yes[n], &b) && b);
    }
    for (size_t n = 0; n < sizeof no / sizeof *no; ++n) {
        b = true;
        CHECK(tod_xml_parse_bool(no[n], &b) && !b);
    }
    for (size_t n = 0; n < sizeof bad_bool / sizeof *bad_bool; ++n) {
        b = true;
        CHECK(!tod_xml_parse_bool(bad_bool[n], &b) && b);
        b = false;
        CHECK(!tod_xml_parse_bool(bad_bool[n], &b) && !b);
    }
    return 0;
}

typedef struct tattr {
    const char *key;
    const char *value;
} tattr;

typedef struct tnode {
    const char *name;
    const tattr *attrs;
    size_t attr_count;
    const char *const *texts;
    size_t text_count;
    const uint16_t *raw_text;
    size_t raw_text_units;
    const struct tnode *first_child;
    const struct tnode *next;
} tnode;

static void emit_str_raw_u16(xbuf *out, const uint16_t *units, size_t count)
{
    xbuf raw = {0};
    for (size_t i = 0; i < count; ++i)
        xbuf_u16le(&raw, units[i]);
    xbuf_str(out, raw.data, raw.len);
    xbuf_free(&raw);
}

static void emit_str_auto(xbuf *out, const char *s, bool utf16)
{
    const size_t len = strlen(s);
    if (!utf16) {
        xbuf_str(out, (const uint8_t *)s, len);
        return;
    }

    xbuf raw = {0};
    for (size_t i = 0; i < len; ++i)
        xbuf_u16le(&raw, (uint8_t)s[i]);
    xbuf_str(out, raw.data, raw.len);
    xbuf_free(&raw);
}

static void emit_tnode(xbuf *b, const tnode *n, bool utf16)
{
    const tnode *stack[16];
    const tnode **siblings = stack;
    size_t capacity = sizeof stack / sizeof *stack;
    size_t count = 0;

    for (const tnode *cur = n; cur; cur = cur->next) {
        if (count == capacity) {
            if (capacity > SIZE_MAX / sizeof *siblings / 2)
                abort();
            capacity *= 2;
            const bool from_stack = siblings == stack;
            const tnode **grown = from_stack
                ? malloc(capacity * sizeof *siblings)
                : realloc(siblings, capacity * sizeof *siblings);
            if (!grown)
                abort();
            if (from_stack)
                memcpy(grown, stack, count * sizeof *siblings);
            siblings = grown;
        }
        siblings[count++] = cur;
        emit_str_auto(b, cur->name, utf16);
        xbuf_u32le(b, (uint32_t)cur->attr_count);
        for (size_t i = 0; i < cur->attr_count; ++i) {
            emit_str_auto(b, cur->attrs[i].key, utf16);
            emit_str_auto(b, cur->attrs[i].value, utf16);
        }
        if (cur->raw_text) {
            xbuf_u32le(b, 1);
            emit_str_raw_u16(b, cur->raw_text, cur->raw_text_units);
        } else {
            xbuf_u32le(b, (uint32_t)cur->text_count);
            for (size_t i = 0; i < cur->text_count; ++i)
                emit_str_auto(b, cur->texts[i], utf16);
        }
        xbuf_u8(b, cur->next ? 1 : 0);
    }

    while (count > 0) {
        const tnode *cur = siblings[--count];
        xbuf_u8(b, cur->first_child ? 1 : 0);
        if (cur->first_child)
            emit_tnode(b, cur->first_child, utf16);
    }
    if (siblings != stack)
        free(siblings);
}

static int test_ansi_cp1252_and_tree(void)
{
    const tattr root_attrs[] = {{"a", "v"}};
    const tattr c2_attrs[] = {{"1", "2"}, {"empty", ""}};
    const char *const c1_texts[] = {"10"};
    const char *const c2_texts[] = {"mixed", "part2"};
    const char *const cp1252[] = {"\x80\x93\xE9\t\n\r"};
    const tnode sub = {.name = "Sub"};
    const tnode c3 = {.name = "C3"};
    const tnode c2 = {.name = "C2", .attrs = c2_attrs, .attr_count = 2,
                      .texts = c2_texts, .text_count = 2, .first_child = &sub,
                      .next = &c3};
    const tnode c1 = {.name = "C1", .texts = c1_texts, .text_count = 1, .next = &c2};
    const tnode tree = {.name = "Root", .attrs = root_attrs, .attr_count = 1,
                        .first_child = &c1};
    const tnode cp1252_node = {.name = "CP1252", .texts = cp1252, .text_count = 1};
    xbuf raw = {0};
    xbuf wire = {0};
    tod_xml_bin_encoding encoding = TOD_XML_BIN_ENC_UTF16LE;
    tod_xml_doc *doc = NULL;
    const char *key;
    const char *value;

    emit_tnode(&raw, &tree, false);
    CHECK(raw.len <= 238u);
    xbuf_wrap_lzo_literals(&wire, raw.data, raw.len);
    CHECK(tod_fmt_probe(wire.data, wire.len) == TOD_FMT_XML_BIN);
    CHECK(tod_xml_bin_validate(wire.data, wire.len, &encoding) == TOD_XML_BIN_OK);
    CHECK(encoding == TOD_XML_BIN_ENC_ANSI);
    CHECK(tod_xml_bin_parse(wire.data, wire.len, &doc) == TOD_XML_BIN_OK);
    CHECK(tod_xml_doc_node_count(doc) == 5);
    const uint32_t root = tod_xml_doc_root(doc);
    CHECK(strcmp(tod_xml_node_name(doc, root), "Root") == 0);
    CHECK(tod_xml_node_parent(doc, root) == TOD_XML_BIN_NO_INDEX);
    CHECK(tod_xml_node_attr_count(doc, root) == 1);
    CHECK(strcmp(tod_xml_node_attr(doc, root, "a"), "v") == 0);
    const uint32_t first = tod_xml_node_first_child(doc, root);
    const uint32_t second = tod_xml_node_next_sibling(doc, first);
    const uint32_t third = tod_xml_node_next_sibling(doc, second);
    CHECK(strcmp(tod_xml_node_name(doc, first), "C1") == 0);
    CHECK(strcmp(tod_xml_node_name(doc, second), "C2") == 0);
    CHECK(strcmp(tod_xml_node_name(doc, third), "C3") == 0);
    CHECK(tod_xml_node_next_sibling(doc, third) == TOD_XML_BIN_NO_INDEX);
    CHECK(tod_xml_node_find_child(doc, root, "C2") == second);
    CHECK(tod_xml_node_next_child_named(doc, first, "C3") == third);
    CHECK(tod_xml_node_parent(doc, first) == root);
    CHECK(tod_xml_node_parent(doc, second) == root);
    CHECK(tod_xml_node_parent(doc, third) == root);
    const uint32_t child = tod_xml_node_first_child(doc, second);
    CHECK(strcmp(tod_xml_node_name(doc, child), "Sub") == 0);
    CHECK(tod_xml_node_parent(doc, child) == second);
    CHECK(tod_xml_node_attr_count(doc, second) == 2);
    CHECK(tod_xml_node_attr_at(doc, second, 0, &key, &value));
    CHECK(strcmp(key, "1") == 0 && strcmp(value, "2") == 0);
    CHECK(tod_xml_node_attr_at(doc, second, 1, &key, &value));
    CHECK(strcmp(key, "empty") == 0 && strcmp(value, "") == 0);
    CHECK(strcmp(tod_xml_node_attr(doc, second, "1"), "2") == 0);
    CHECK(strcmp(tod_xml_node_attr(doc, second, "empty"), "") == 0);
    CHECK(strcmp(tod_xml_node_text(doc, first), "10") == 0);
    CHECK(tod_xml_node_text_count(doc, second) == 2);
    CHECK(strcmp(tod_xml_node_text(doc, second), "mixed") == 0);
    CHECK(strcmp(tod_xml_node_text_at(doc, second, 0), "mixed") == 0);
    CHECK(strcmp(tod_xml_node_text_at(doc, second, 1), "part2") == 0);
    CHECK(tod_xml_node_text_count(doc, third) == 0);
    CHECK(tod_xml_node_first_child(doc, third) == TOD_XML_BIN_NO_INDEX);
    tod_xml_doc_free(doc);

    raw.len = 0;
    emit_tnode(&raw, &cp1252_node, false);
    xbuf_wrap_store(&wire, raw.data, raw.len, false);
    CHECK(tod_xml_bin_parse(wire.data, wire.len, &doc) == TOD_XML_BIN_OK);
    CHECK(strcmp(tod_xml_node_text(doc, tod_xml_doc_root(doc)),
                 "\xE2\x82\xAC\xE2\x80\x9C\xC3\xA9\t\n\r") == 0);
    tod_xml_doc_free(doc);
    xbuf_free(&wire);
    xbuf_free(&raw);
    return 0;
}

static int test_utf16le_long_and_scale(void)
{
    const uint16_t unicode[] = {0x00e9, 0x6b66, 0xd83d, 0xde00};
    const tnode unicode_node = {.name = "Unicode", .raw_text = unicode,
                                .raw_text_units = sizeof unicode / sizeof *unicode};
    xbuf raw = {0};
    xbuf wire = {0};
    tod_xml_doc *doc = NULL;

    emit_tnode(&raw, &unicode_node, true);
    xbuf_wrap_store(&wire, raw.data, raw.len, true);
    CHECK(tod_xml_bin_parse(wire.data, wire.len, &doc) == TOD_XML_BIN_OK);
    CHECK(tod_xml_doc_encoding(doc) == TOD_XML_BIN_ENC_UTF16LE);
    CHECK(strcmp(tod_xml_node_text(doc, tod_xml_doc_root(doc)),
                 "\xC3\xA9\xE6\xAD\xA6\xF0\x9F\x98\x80") == 0);
    tod_xml_doc_free(doc);

    for (unsigned utf16 = 0; utf16 < 2; ++utf16) {
        char short_text[131];
        char long_text[265];
        const size_t unit_bytes = utf16 ? 2u : 1u;
        const size_t short_len = 130u / unit_bytes;
        const size_t long_len = 264u / unit_bytes;
        memset(short_text, 's', short_len);
        short_text[short_len] = '\0';
        memset(long_text, 'L', long_len);
        long_text[long_len] = '\0';
        const char *const texts[] = {short_text, long_text};
        const tnode node = {.name = "Lengths", .texts = texts, .text_count = 2};

        raw.len = 0;
        emit_tnode(&raw, &node, utf16 != 0);
        xbuf_wrap_store(&wire, raw.data, raw.len, utf16 != 0);
        CHECK(tod_xml_bin_parse(wire.data, wire.len, &doc) == TOD_XML_BIN_OK);
        CHECK(tod_xml_doc_encoding(doc) == (utf16 ? TOD_XML_BIN_ENC_UTF16LE
                                                 : TOD_XML_BIN_ENC_ANSI));
        const uint32_t root = tod_xml_doc_root(doc);
        CHECK(tod_xml_node_text_count(doc, root) == 2);
        CHECK(strcmp(tod_xml_node_text_at(doc, root, 0), short_text) == 0);
        CHECK(strcmp(tod_xml_node_text_at(doc, root, 1), long_text) == 0);
        tod_xml_doc_free(doc);
    }

    enum { SIBLINGS = 500 };
    tnode siblings[SIBLINGS] = {0};
    char wide_text[141];
    memset(wide_text, 'w', sizeof wide_text - 1u);
    wide_text[sizeof wide_text - 1u] = '\0';
    const char *const wide_texts[] = {wide_text};
    for (size_t i = 0; i < SIBLINGS; ++i) {
        siblings[i].name = "Middle";
        siblings[i].texts = wide_texts;
        siblings[i].text_count = 1;
        if (i + 1u < SIBLINGS)
            siblings[i].next = &siblings[i + 1u];
    }
    siblings[0].name = "First";
    siblings[SIBLINGS - 1].name = "Last";
    const tnode wide = {.name = "Wide", .first_child = siblings};
    raw.len = 0;
    emit_tnode(&raw, &wide, false);
    CHECK(raw.len > 70000u && raw.len <= 2u * 65536u);
    xbuf_wrap_store(&wire, raw.data, raw.len, false);
    CHECK(tod_fmt_probe(wire.data, wire.len) == TOD_FMT_XML_BIN);
    CHECK(tod_xml_bin_parse(wire.data, wire.len, &doc) == TOD_XML_BIN_OK);
    CHECK(tod_xml_doc_node_count(doc) == SIBLINGS + 1u);
    uint32_t node = tod_xml_node_first_child(doc, tod_xml_doc_root(doc));
    CHECK(strcmp(tod_xml_node_name(doc, node), "First") == 0);
    size_t count = 0;
    uint32_t last = TOD_XML_BIN_NO_INDEX;
    for (; node != TOD_XML_BIN_NO_INDEX; node = tod_xml_node_next_sibling(doc, node)) {
        CHECK(count < SIBLINGS);
        CHECK(strcmp(tod_xml_node_text(doc, node), wide_text) == 0);
        last = node;
        ++count;
    }
    CHECK(count == SIBLINGS);
    CHECK(strcmp(tod_xml_node_name(doc, last), "Last") == 0);
    tod_xml_doc_free(doc);

    tnode deep[65] = {0};
    for (size_t i = 0; i < sizeof deep / sizeof *deep; ++i) {
        deep[i].name = "Depth";
        if (i + 1u < sizeof deep / sizeof *deep)
            deep[i].first_child = &deep[i + 1u];
    }
    raw.len = 0;
    emit_tnode(&raw, deep, false);
    xbuf_wrap_store(&wire, raw.data, raw.len, false);
    CHECK(tod_xml_bin_parse(wire.data, wire.len, &doc) == TOD_XML_BIN_OK);
    CHECK(tod_xml_doc_node_count(doc) == 65u);
    node = tod_xml_doc_root(doc);
    for (size_t i = 0; i < 65u; ++i) {
        CHECK(node != TOD_XML_BIN_NO_INDEX);
        node = tod_xml_node_first_child(doc, node);
    }
    CHECK(node == TOD_XML_BIN_NO_INDEX);
    tod_xml_doc_free(doc);
    xbuf_free(&wire);
    xbuf_free(&raw);
    return 0;
}

static int check_typed_document(const tod_xml_doc *doc)
{
    const uint32_t root = tod_xml_doc_root(doc);
    const uint32_t signed_node = tod_xml_node_find_child(doc, root, "Signed");
    const uint32_t unsigned_node = tod_xml_node_find_child(doc, root, "Unsigned");
    const uint32_t bool_node = tod_xml_node_find_child(doc, root, "Boolean");
    const uint32_t split_node = tod_xml_node_find_child(doc, root, "Split");
    int32_t i;
    uint32_t u;
    bool b;

    CHECK(tod_xml_node_text_i32(doc, signed_node, &i) && i == -42);
    CHECK(tod_xml_node_text_u32(doc, unsigned_node, &u) && u == UINT32_MAX);
    CHECK(tod_xml_node_text_bool(doc, bool_node, &b) && b);
    CHECK(tod_xml_node_attr_i32(doc, root, "signed", &i) && i == INT32_MIN);
    CHECK(tod_xml_node_attr_u32(doc, root, "unsigned", &u) && u == 42);
    CHECK(tod_xml_node_attr_bool(doc, root, "enabled", &b) && !b);
    CHECK(tod_xml_node_text_count(doc, split_node) == 2u);
    CHECK(!tod_xml_node_text_i32(doc, split_node, &i) && i == INT32_MIN);
    CHECK(!tod_xml_node_text_u32(doc, split_node, &u) && u == 42u);
    CHECK(!tod_xml_node_text_bool(doc, split_node, &b) && !b);
    return 0;
}

static bool create_unique_dir(char *out, size_t cap)
{
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        uint64_t nonce = 0;
        if (!tod_platform_random_bytes(&nonce, sizeof(nonce)))
            return false;
        int len = snprintf(out, cap, TOD_TEST_TMP_DIR "/tod_xmlbin_%016" PRIx64, nonce);
        if (len < 0 || (size_t)len >= cap)
            return false;
        if (mkdir(out, 0700) == 0)
            return true;
        if (errno != EEXIST)
            return false;
    }
    return false;
}

static int check_vfs_override(const xbuf *base_wire, const xbuf *patch_wire)
{
    char dir_path[512];
    char base_path[sizeof(dir_path) + sizeof("/base.lot") - 1];
    char patch_path[sizeof(dir_path) + sizeof("/patch.lot") - 1];
    const char entry_path[] = "Config/Sample.xml.bin";
    tod_vfs *vfs = NULL;
    tod_xml_doc *doc = NULL;

    CHECK(create_unique_dir(dir_path, sizeof(dir_path)));
    int base_len = snprintf(base_path, sizeof(base_path), "%s/base.lot", dir_path);
    int patch_len = snprintf(patch_path, sizeof(patch_path), "%s/patch.lot", dir_path);
    bool base_valid = base_len >= 0 && (size_t)base_len < sizeof(base_path);
    bool patch_valid = patch_len >= 0 && (size_t)patch_len < sizeof(patch_path);
    bool passed = base_valid && patch_valid &&
                  make_test_lot(base_path, "Config", "Sample.xml.bin",
                                base_wire->data, base_wire->len) &&
                  make_test_lot(patch_path, "Config", "Sample.xml.bin",
                                patch_wire->data, patch_wire->len) &&
                  tod_vfs_init(&vfs) == TOD_VFS_OK &&
                  tod_vfs_mount_lot(vfs, base_path, NULL) == TOD_VFS_OK &&
                  tod_vfs_mount_lot(vfs, patch_path, NULL) == TOD_VFS_OK &&
                  tod_xml_bin_load_vfs(NULL, entry_path, &doc) == TOD_XML_BIN_ERR_ARG &&
                  tod_xml_bin_load_vfs(vfs, NULL, &doc) == TOD_XML_BIN_ERR_ARG &&
                  tod_xml_bin_load_vfs(vfs, "Config/Missing.xml.bin", &doc) == TOD_XML_BIN_ERR_VFS &&
                  tod_xml_bin_load_vfs(vfs, "Config\\Sample.xml.bin", &doc) == TOD_XML_BIN_OK;
    if (passed) {
        const char *name = tod_xml_node_name(doc, tod_xml_doc_root(doc));
        passed = name && strcmp(name, "Patch") == 0 && check_typed_document(doc) == 0;
    }

    if (doc)
        tod_xml_doc_free(doc);
    if (vfs)
        tod_vfs_shutdown(vfs);
    if (base_valid)
        remove(base_path);
    if (patch_valid)
        remove(patch_path);
    rmdir(dir_path);
    CHECK(passed);
    return 0;
}

static int test_typed_accessors_and_vfs(void)
{
    const tattr attrs[] = {{"signed", "-2147483648"}, {"unsigned", "+42"},
                           {"enabled", "No"}};
    const char *const signed_text[] = {"-42"};
    const char *const unsigned_text[] = {"4294967295"};
    const char *const bool_text[] = {"YES"};
    const char *const split_text[] = {"1", "0"};
    const tnode split_node = {.name = "Split", .texts = split_text, .text_count = 2};
    const tnode boolean = {.name = "Boolean", .texts = bool_text, .text_count = 1,
                           .next = &split_node};
    const tnode unsigned_node = {.name = "Unsigned", .texts = unsigned_text,
                                 .text_count = 1, .next = &boolean};
    const tnode signed_node = {.name = "Signed", .texts = signed_text,
                               .text_count = 1, .next = &unsigned_node};
    const tnode patch = {.name = "Patch", .attrs = attrs, .attr_count = 3,
                         .first_child = &signed_node};
    const tnode base = {.name = "Base"};
    xbuf raw = {0};
    xbuf base_wire = {0};
    xbuf patch_wire = {0};

    CHECK(check_typed_literals() == 0);
    emit_tnode(&raw, &base, false);
    xbuf_wrap_store(&base_wire, raw.data, raw.len, false);
    raw.len = 0;
    emit_tnode(&raw, &patch, false);
    xbuf_wrap_store(&patch_wire, raw.data, raw.len, false);
    xbuf_free(&raw);
    const int result = check_vfs_override(&base_wire, &patch_wire);
    xbuf_free(&base_wire);
    xbuf_free(&patch_wire);
    return result;
}

static int check_bad_xmlbin(const uint8_t *wire, size_t wire_len,
                            tod_xml_bin_status expected)
{
    tod_xml_doc *doc = (tod_xml_doc *)&doc;
    tod_xml_bin_encoding enc = (tod_xml_bin_encoding)99;

    CHECK(tod_xml_bin_parse(wire, wire_len, &doc) == expected);
    CHECK(doc == NULL);
    CHECK(tod_xml_bin_validate(wire, wire_len, &enc) == expected);
    CHECK(enc == (tod_xml_bin_encoding)99);
    CHECK(tod_fmt_probe(wire, wire_len) == TOD_FMT_UNKNOWN);
    return 0;
}

static int test_malformed_and_limits(void)
{
    const uint8_t empty_stream[] = {0, 0};
    const struct {
        uint8_t data[15];
        size_t len;
        tod_xml_bin_status status;
    } bad_wire[] = {
        {{0}, 0, TOD_XML_BIN_ERR_FORMAT},
        {{0}, 1, TOD_XML_BIN_ERR_FORMAT},
        {{0, 0}, 2, TOD_XML_BIN_ERR_FORMAT},
        {{0, 0, 0}, 3, TOD_XML_BIN_ERR_FORMAT},
        {{0, 0, 0, 1}, 4, TOD_XML_BIN_ERR_FORMAT},
        {{0, 0, 0, 0}, 4, TOD_XML_BIN_ERR_FORMAT},
        {{0, 0, 0, 0, 0}, 5, TOD_XML_BIN_ERR_FORMAT},
        {{0x81}, 1, TOD_XML_BIN_ERR_FORMAT},
        {{0, 0, 0, 0, 0, 0}, 6, TOD_XML_BIN_ERR_FORMAT},
        {{0x82, 1, 1, 0xff, 0}, 5, TOD_XML_BIN_ERR_UNSUPPORTED_CODEC},
        {{0x83, 1, 1, 0xff, 0}, 5, TOD_XML_BIN_ERR_UNSUPPORTED_CODEC},
        {{0x84, 0x01, 0x00, 0xff, 0xff, 0x00}, 6, TOD_XML_BIN_ERR_CORRUPT_DATA},
        {{0x81, 0x0b, 0x0b, 1, 'A'}, 3 + 12,
         TOD_XML_BIN_ERR_CORRUPT_DATA},
    };
    const struct {
        uint8_t data[14];
        size_t len;
        bool utf16;
        tod_xml_bin_status status;
    } bad_payload[] = {
        {{0xff}, 1, false, TOD_XML_BIN_ERR_FORMAT},
        {{0xff, 0x01}, 2, false, TOD_XML_BIN_ERR_FORMAT},
        {{0x05, 'A'}, 2, false, TOD_XML_BIN_ERR_FORMAT},
        {{0xff, 0xff, 0xff}, 3, false, TOD_XML_BIN_ERR_LIMIT},
        {{3, 'A', 0, 'B', 0, 0, 0, 0, 0, 0, 0, 0, 0}, 13, true,
         TOD_XML_BIN_ERR_ENCODING},
        {{4, 0, 0xd8, 'A', 0}, 14, true, TOD_XML_BIN_ERR_ENCODING},
        {{1, 'A', 0, 0, 0, 0, 0, 0, 0, 0, 2, 0}, 12, false, TOD_XML_BIN_ERR_FORMAT},
        {{1, 'A', 0, 0, 0, 0, 0, 0, 0, 0, 0, 2}, 12, false, TOD_XML_BIN_ERR_FORMAT},
        {{1, 'A', 0, 0, 0, 0, 0, 0, 0, 0, 1, 0}, 12, false, TOD_XML_BIN_ERR_FORMAT},
        {{1, 'A'}, 13, false, TOD_XML_BIN_ERR_FORMAT},
        {{1, 'A', 0xff, 0xff, 0xff, 0xff}, 12, false, TOD_XML_BIN_ERR_LIMIT},
        {{1, 'A', 0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff}, 12, false, TOD_XML_BIN_ERR_LIMIT},
    };
    const uint8_t bad_ansi[] = {'\0', 0x01, 0x7f, 0x81, 0x8d, 0x8f, 0x90, 0x9d};
    const uint16_t bad_utf16[] = {0xd800, 0xdc00, 0x0000, 0x0001, 0x007f,
                                  0x0085, 0xfffe, 0xffff};
    const tattr empty_key = {"", "value"};
    const tattr spaced_key = {"a b", "value"};
    const tnode bad_nodes[] = {
        {.name = ""}, {.name = "1abc"}, {.name = "a b"},
        {.name = "A", .attrs = &empty_key, .attr_count = 1},
        {.name = "A", .attrs = &spaced_key, .attr_count = 1},
    };
    tod_xml_doc *doc = NULL;
    xbuf raw = {0};
    xbuf wire = {0};

    CHECK(tod_xml_bin_parse(NULL, 1, &doc) == TOD_XML_BIN_ERR_ARG);
    CHECK(tod_xml_bin_parse(empty_stream, 2, NULL) == TOD_XML_BIN_ERR_ARG);
    CHECK(tod_xml_bin_validate(NULL, 1, NULL) == TOD_XML_BIN_ERR_ARG);
    for (size_t i = 0; i < sizeof bad_wire / sizeof bad_wire[0]; ++i)
        CHECK(check_bad_xmlbin(bad_wire[i].data, bad_wire[i].len, bad_wire[i].status) == 0);

    const uint8_t trailing_wire[] = {
        0x81, 0x0b, 0x0b, 1, 'A', [15] = 0, [16] = 0xff
    };
    CHECK(check_bad_xmlbin(trailing_wire, sizeof trailing_wire, TOD_XML_BIN_ERR_FORMAT) == 0);

    const size_t second_block_offset = 5u + 65536u;
    const size_t invalid_first_len = second_block_offset + 6u;
    uint8_t *invalid_first = calloc(invalid_first_len, 1);
    CHECK(invalid_first != NULL);
    invalid_first[0] = 0x01;
    memset(invalid_first + 1, 0xff, 4);
    invalid_first[second_block_offset] = 0x02;
    const int invalid_first_result = check_bad_xmlbin(invalid_first, invalid_first_len,
                                                       TOD_XML_BIN_ERR_FORMAT);
    free(invalid_first);
    CHECK(invalid_first_result == 0);

    const size_t oversized_len = TOD_XML_BIN_MAX_WIRE_BYTES + 1u;
    uint8_t *oversized = calloc(oversized_len, 1);
    CHECK(oversized != NULL);
    const int oversized_result = check_bad_xmlbin(oversized, oversized_len, TOD_XML_BIN_ERR_LIMIT);
    free(oversized);
    CHECK(oversized_result == 0);

    for (size_t i = 0; i < sizeof bad_payload / sizeof bad_payload[0]; ++i) {
        wire.len = 0;
        xbuf_wrap_store(&wire, bad_payload[i].data, bad_payload[i].len, bad_payload[i].utf16);
        CHECK(check_bad_xmlbin(wire.data, wire.len, bad_payload[i].status) == 0);
    }
    for (size_t i = 0; i < sizeof bad_ansi / sizeof bad_ansi[0]; ++i) {
        const uint8_t payload[12] = {1, bad_ansi[i]};
        wire.len = 0;
        xbuf_wrap_store(&wire, payload, sizeof payload, false);
        CHECK(check_bad_xmlbin(wire.data, wire.len, TOD_XML_BIN_ERR_ENCODING) == 0);
    }
    for (size_t i = 0; i < sizeof bad_utf16 / sizeof bad_utf16[0]; ++i) {
        const uint8_t payload[13] = {2, (uint8_t)bad_utf16[i], (uint8_t)(bad_utf16[i] >> 8)};
        wire.len = 0;
        xbuf_wrap_store(&wire, payload, sizeof payload, true);
        CHECK(check_bad_xmlbin(wire.data, wire.len, TOD_XML_BIN_ERR_ENCODING) == 0);
    }
    for (size_t i = 0; i < sizeof bad_nodes / sizeof bad_nodes[0]; ++i) {
        raw.len = 0;
        wire.len = 0;
        emit_tnode(&raw, &bad_nodes[i], false);
        xbuf_wrap_store(&wire, raw.data, raw.len, false);
        CHECK(check_bad_xmlbin(wire.data, wire.len, TOD_XML_BIN_ERR_FORMAT) == 0);
    }

    tnode chain[66] = {0};
    const size_t chain_len = sizeof chain / sizeof chain[0];
    for (size_t i = 0; i < chain_len; ++i) {
        chain[i].name = "A";
        chain[i].first_child = i + 1 < chain_len ? &chain[i + 1] : NULL;
    }
    raw.len = 0;
    wire.len = 0;
    emit_tnode(&raw, &chain[0], false);
    xbuf_wrap_store(&wire, raw.data, raw.len, false);
    const int result = check_bad_xmlbin(wire.data, wire.len, TOD_XML_BIN_ERR_LIMIT);
    xbuf_free(&wire);
    xbuf_free(&raw);
    CHECK(result == 0);
    return 0;
}

int main(void)
{
    int result = test_block_stream_direct();
    result |= test_ansi_cp1252_and_tree();
    result |= test_utf16le_long_and_scale();
    result |= test_typed_accessors_and_vfs();
    result |= test_malformed_and_limits();
    return result;
}
