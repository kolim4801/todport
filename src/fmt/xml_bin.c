/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/xml_bin.h"
#include "vfs/lot.h"

#include <stdlib.h>
#include <string.h>

typedef struct tod_xml_node {
    uint32_t name_off, parent, first_child, last_child, next_sibling;
    uint32_t first_attr, attr_count, first_text, text_count;
} tod_xml_node;

typedef struct tod_xml_attr {
    uint32_t key_off, val_off;
} tod_xml_attr;

struct tod_xml_doc {
    tod_xml_bin_encoding encoding;
    tod_xml_node *nodes;
    size_t node_count, node_cap;
    tod_xml_attr *attrs;
    size_t attr_count, attr_cap;
    uint32_t *texts;
    size_t text_count, text_cap;
    char *strings;
    size_t str_used, str_cap;
};

typedef enum { STR_ELEM_NAME = 0, STR_ATTR_KEY = 1, STR_VALUE = 2 } xml_str_role;

typedef struct {
    tod_lot_stream *stream;
    uint8_t *str_buf;
    size_t str_buf_cap;
    tod_xml_bin_encoding enc;
    tod_xml_doc *doc;
    size_t node_count, attr_count, text_count, utf8_used;
} xml_parse_ctx;

static uint16_t xml_u16le(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t xml_u32le(const uint8_t *p)
{
    return xml_u16le(p) | ((uint32_t)xml_u16le(p + 2) << 16);
}

static const uint16_t cp1252[32] = {
    0x20ac, 0,      0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
    0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0,      0x017d, 0,
    0,      0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
    0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0,      0x017e, 0x0178
};

static bool xml_space(uint32_t cp)
{
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r';
}

static bool xml_name_start(uint32_t cp)
{
    return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
           cp == '_' || cp == ':' || cp >= 0x80u;
}

static bool xml_name_cont(uint32_t cp)
{
    return xml_name_start(cp) || (cp >= '0' && cp <= '9') || cp == '-' || cp == '.';
}

static size_t utf8_cp_len(uint32_t cp)
{
    if (cp <= 0x7f)
        return 1;
    if (cp <= 0x7ff)
        return 2;
    if (cp <= 0xffff)
        return 3;
    return 4;
}

static char *utf8_write(char *dst, uint32_t cp)
{
    static const uint8_t prefix[] = {0, 0, 0xc0, 0xe0, 0xf0};
    size_t len = utf8_cp_len(cp);
    unsigned char *bytes = (unsigned char *)dst;

    for (size_t i = len - 1; i > 0; --i) {
        bytes[i] = (unsigned char)(0x80u | (cp & 0x3fu));
        cp >>= 6;
    }
    bytes[0] = (unsigned char)(prefix[len] | cp);
    return dst + len;
}

static tod_xml_bin_status xml_grow(void **storage, size_t *cap, size_t need,
                                  size_t max, size_t elem_size)
{
    if (max > SIZE_MAX / elem_size)
        max = SIZE_MAX / elem_size;
    if (need > max)
        return TOD_XML_BIN_ERR_LIMIT;
    if (need <= *cap)
        return TOD_XML_BIN_OK;

    size_t next = *cap ? *cap : (max < 16 ? max : 16);
    while (next < need)
        next = next > max / 2 ? max : next * 2;

    void *grown = realloc(*storage, next * elem_size);
    if (!grown)
        return TOD_XML_BIN_ERR_NOMEM;
    *storage = grown;
    *cap = next;
    return TOD_XML_BIN_OK;
}

static tod_xml_bin_status xml_grow_nodes(tod_xml_doc *doc, size_t need)
{
    void *storage = doc->nodes;
    tod_xml_bin_status status = xml_grow(&storage, &doc->node_cap, need,
                                        TOD_XML_BIN_MAX_NODES, sizeof(*doc->nodes));
    doc->nodes = storage;
    return status;
}

static tod_xml_bin_status xml_grow_attrs(tod_xml_doc *doc, size_t need)
{
    void *storage = doc->attrs;
    tod_xml_bin_status status = xml_grow(&storage, &doc->attr_cap, need,
                                        TOD_XML_BIN_MAX_ATTRS, sizeof(*doc->attrs));
    doc->attrs = storage;
    return status;
}

static tod_xml_bin_status xml_grow_texts(tod_xml_doc *doc, size_t need)
{
    void *storage = doc->texts;
    tod_xml_bin_status status = xml_grow(&storage, &doc->text_cap, need,
                                        TOD_XML_BIN_MAX_TEXTS, sizeof(*doc->texts));
    doc->texts = storage;
    return status;
}

static tod_xml_bin_status xml_grow_strings(tod_xml_doc *doc, size_t need)
{
    void *storage = doc->strings;
    tod_xml_bin_status status = xml_grow(&storage, &doc->str_cap, need,
                                        TOD_XML_BIN_MAX_UTF8_BYTES, sizeof(*doc->strings));
    doc->strings = storage;
    return status;
}

static bool xml_read_cp(const uint8_t **src, const uint8_t *end,
                        tod_xml_bin_encoding enc, uint32_t *out)
{
    const uint8_t *p = *src;
    uint32_t cp;

    if (enc == TOD_XML_BIN_ENC_ANSI) {
        cp = *p++;
        if (cp >= 0x80 && cp <= 0x9f)
            cp = cp1252[cp - 0x80];
    } else {
        if (end - p < 2)
            return false;
        cp = xml_u16le(p);
        p += 2;
        if (cp >= 0xd800 && cp <= 0xdbff) {
            if (end - p < 2)
                return false;
            uint32_t low = xml_u16le(p);
            if (low < 0xdc00 || low > 0xdfff)
                return false;
            p += 2;
            cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
        } else if (cp >= 0xdc00 && cp <= 0xdfff) {
            return false;
        }
    }

    if ((cp < 0x20 && !xml_space(cp)) || (cp >= 0x7f && cp <= 0x9f) ||
        cp == 0xfffe || cp == 0xffff)
        return false;
    *out = cp;
    *src = p;
    return true;
}

static tod_xml_bin_status xml_map_lot_status(tod_lot_status status)
{
    switch (status) {
    case TOD_LOT_OK:
        return TOD_XML_BIN_OK;
    case TOD_LOT_ERR_UNSUPPORTED_CODEC:
        return TOD_XML_BIN_ERR_UNSUPPORTED_CODEC;
    case TOD_LOT_ERR_CORRUPT_DATA:
        return TOD_XML_BIN_ERR_CORRUPT_DATA;
    case TOD_LOT_ERR_LIMIT:
        return TOD_XML_BIN_ERR_LIMIT;
    case TOD_LOT_ERR_NOMEM:
        return TOD_XML_BIN_ERR_NOMEM;
    default:
        return TOD_XML_BIN_ERR_FORMAT;
    }
}

static tod_xml_bin_status ctx_read_bytes(xml_parse_ctx *ctx, uint8_t *dst, size_t n)
{
    return xml_map_lot_status(tod_lot_stream_read(ctx->stream, dst, n));
}

static tod_xml_bin_status ctx_read_str(xml_parse_ctx *ctx, xml_str_role role,
                                       uint32_t *out_off)
{
    uint8_t b0 = 0;
    tod_xml_bin_status status = ctx_read_bytes(ctx, &b0, 1u);
    if (status != TOD_XML_BIN_OK)
        return status;

    size_t wire_len = b0;
    if (wire_len == 0xFFu) {
        uint8_t ext[2];
        status = ctx_read_bytes(ctx, ext, 2u);
        if (status != TOD_XML_BIN_OK)
            return status;
        wire_len = xml_u16le(ext);
    }
    if (wire_len > TOD_XML_BIN_MAX_STRING_BYTES)
        return TOD_XML_BIN_ERR_LIMIT;
    if (wire_len > ctx->str_buf_cap) {
        void *storage = ctx->str_buf;
        status = xml_grow(&storage, &ctx->str_buf_cap, wire_len,
                          TOD_XML_BIN_MAX_STRING_BYTES, 1u);
        if (status != TOD_XML_BIN_OK)
            return status;
        ctx->str_buf = storage;
    }
    if (wire_len > 0u) {
        status = ctx_read_bytes(ctx, ctx->str_buf, wire_len);
        if (status != TOD_XML_BIN_OK)
            return status;
    }

    uint8_t empty_dummy = 0;
    const uint8_t *start = wire_len ? ctx->str_buf : &empty_dummy;
    const uint8_t *end = start + wire_len;

    bool role_ok = role == STR_VALUE || wire_len > 0u;
    bool first = true;
    size_t needed = 1u;
    const size_t quota = TOD_XML_BIN_MAX_UTF8_BYTES;
    const size_t available = quota - ctx->utf8_used;
    bool fits = needed <= available;
    for (const uint8_t *p = start; p < end;) {
        uint32_t cp;
        if (!xml_read_cp(&p, end, ctx->enc, &cp))
            return TOD_XML_BIN_ERR_ENCODING;
        if (role == STR_ELEM_NAME) {
            if (!(first ? xml_name_start(cp) : xml_name_cont(cp)))
                role_ok = false;
        } else if (role == STR_ATTR_KEY && !xml_name_cont(cp)) {
            role_ok = false;
        }
        first = false;

        size_t len = utf8_cp_len(cp);
        fits = fits && len <= available - needed;
        if (fits)
            needed += len;
    }
    if (!role_ok)
        return TOD_XML_BIN_ERR_FORMAT;
    if (!fits)
        return TOD_XML_BIN_ERR_LIMIT;

    uint32_t off = TOD_XML_BIN_NO_INDEX;
    if (ctx->doc) {
        tod_xml_doc *doc = ctx->doc;
        if (doc->str_used > quota || needed > quota - doc->str_used)
            return TOD_XML_BIN_ERR_LIMIT;
        status = xml_grow_strings(doc, doc->str_used + needed);
        if (status != TOD_XML_BIN_OK)
            return status;

        off = (uint32_t)doc->str_used;
        char *dst = doc->strings + off;
        for (const uint8_t *p = start; p < end;) {
            uint32_t cp;
            if (!xml_read_cp(&p, end, ctx->enc, &cp))
                return TOD_XML_BIN_ERR_ENCODING;
            dst = utf8_write(dst, cp);
        }
        *dst = '\0';
        doc->str_used += needed;
    }

    ctx->utf8_used += needed;
    if (out_off)
        *out_off = off;
    return TOD_XML_BIN_OK;
}

const char *tod_xml_bin_status_str(tod_xml_bin_status status)
{
    switch (status) {
    case TOD_XML_BIN_OK: return "ok";
    case TOD_XML_BIN_ERR_ARG: return "invalid argument";
    case TOD_XML_BIN_ERR_FORMAT: return "invalid format";
    case TOD_XML_BIN_ERR_UNSUPPORTED_CODEC: return "unsupported codec";
    case TOD_XML_BIN_ERR_CORRUPT_DATA: return "corrupt data";
    case TOD_XML_BIN_ERR_ENCODING: return "invalid encoding";
    case TOD_XML_BIN_ERR_LIMIT: return "limit exceeded";
    case TOD_XML_BIN_ERR_NOMEM: return "out of memory";
    case TOD_XML_BIN_ERR_VFS: return "VFS error";
    }
    return "unknown status";
}

void tod_xml_doc_free(tod_xml_doc *doc)
{
    if (!doc)
        return;
    free(doc->nodes);
    free(doc->attrs);
    free(doc->texts);
    free(doc->strings);
    free(doc);
}

tod_xml_bin_encoding tod_xml_doc_encoding(const tod_xml_doc *doc)
{
    return doc ? doc->encoding : TOD_XML_BIN_ENC_ANSI;
}

size_t tod_xml_doc_node_count(const tod_xml_doc *doc)
{
    return doc ? doc->node_count : 0;
}

uint32_t tod_xml_doc_root(const tod_xml_doc *doc)
{
    return tod_xml_doc_node_count(doc) ? 0 : TOD_XML_BIN_NO_INDEX;
}

static const tod_xml_node *xml_get_node(const tod_xml_doc *doc, uint32_t node)
{
    return doc && node < doc->node_count ? &doc->nodes[node] : NULL;
}

static const char *xml_get_str(const tod_xml_doc *doc, uint32_t off)
{
    return off < doc->str_used ? doc->strings + off : NULL;
}

const char *tod_xml_node_name(const tod_xml_doc *doc, uint32_t node)
{
    const tod_xml_node *entry = xml_get_node(doc, node);
    return entry ? xml_get_str(doc, entry->name_off) : NULL;
}

uint32_t tod_xml_node_parent(const tod_xml_doc *doc, uint32_t node)
{
    const tod_xml_node *entry = xml_get_node(doc, node);
    return entry ? entry->parent : TOD_XML_BIN_NO_INDEX;
}

uint32_t tod_xml_node_first_child(const tod_xml_doc *doc, uint32_t node)
{
    const tod_xml_node *entry = xml_get_node(doc, node);
    return entry ? entry->first_child : TOD_XML_BIN_NO_INDEX;
}

uint32_t tod_xml_node_next_sibling(const tod_xml_doc *doc, uint32_t node)
{
    const tod_xml_node *entry = xml_get_node(doc, node);
    return entry ? entry->next_sibling : TOD_XML_BIN_NO_INDEX;
}

static uint32_t xml_find_named(const tod_xml_doc *doc, uint32_t node, const char *name)
{
    if (name) {
        for (; node != TOD_XML_BIN_NO_INDEX; node = tod_xml_node_next_sibling(doc, node)) {
            const char *candidate = tod_xml_node_name(doc, node);
            if (candidate && strcmp(candidate, name) == 0)
                return node;
        }
    }
    return TOD_XML_BIN_NO_INDEX;
}

uint32_t tod_xml_node_find_child(const tod_xml_doc *doc, uint32_t parent, const char *name)
{
    return xml_find_named(doc, tod_xml_node_first_child(doc, parent), name);
}

uint32_t tod_xml_node_next_child_named(const tod_xml_doc *doc, uint32_t prev_child,
                                       const char *name)
{
    return xml_find_named(doc, tod_xml_node_next_sibling(doc, prev_child), name);
}

size_t tod_xml_node_attr_count(const tod_xml_doc *doc, uint32_t node)
{
    const tod_xml_node *entry = xml_get_node(doc, node);
    return entry ? entry->attr_count : 0;
}

bool tod_xml_node_attr_at(const tod_xml_doc *doc, uint32_t node, size_t index,
                          const char **out_key, const char **out_val)
{
    if (out_key)
        *out_key = NULL;
    if (out_val)
        *out_val = NULL;

    const tod_xml_node *entry = xml_get_node(doc, node);
    if (!entry || index >= entry->attr_count || entry->first_attr >= doc->attr_count ||
        index >= doc->attr_count - entry->first_attr)
        return false;

    const tod_xml_attr *attr = &doc->attrs[entry->first_attr + index];
    const char *key = xml_get_str(doc, attr->key_off);
    const char *val = xml_get_str(doc, attr->val_off);
    if (!key || !val)
        return false;
    if (out_key)
        *out_key = key;
    if (out_val)
        *out_val = val;
    return true;
}

const char *tod_xml_node_attr(const tod_xml_doc *doc, uint32_t node, const char *key)
{
    if (!key)
        return NULL;

    size_t count = tod_xml_node_attr_count(doc, node);
    for (size_t i = 0; i < count; ++i) {
        const char *candidate, *val;
        if (tod_xml_node_attr_at(doc, node, i, &candidate, &val) &&
            strcmp(candidate, key) == 0)
            return val;
    }
    return NULL;
}

size_t tod_xml_node_text_count(const tod_xml_doc *doc, uint32_t node)
{
    const tod_xml_node *entry = xml_get_node(doc, node);
    return entry ? entry->text_count : 0;
}

const char *tod_xml_node_text_at(const tod_xml_doc *doc, uint32_t node, size_t index)
{
    const tod_xml_node *entry = xml_get_node(doc, node);
    if (!entry || index >= entry->text_count || entry->first_text >= doc->text_count ||
        index >= doc->text_count - entry->first_text)
        return NULL;
    return xml_get_str(doc, doc->texts[entry->first_text + index]);
}

const char *tod_xml_node_text(const tod_xml_doc *doc, uint32_t node)
{
    return tod_xml_node_text_at(doc, node, 0);
}

static const char *xml_skip_space(const char *s)
{
    while (xml_space((unsigned char)*s))
        ++s;
    return s;
}

static bool xml_parse_magnitude(const char *s, uint32_t limit, uint32_t *out)
{
    if (*s < '0' || *s > '9')
        return false;

    uint32_t value = 0;
    do {
        uint32_t digit = (uint32_t)(*s++ - '0');
        if (value > (limit - digit) / 10)
            return false;
        value = value * 10 + digit;
    } while (*s >= '0' && *s <= '9');

    if (*xml_skip_space(s))
        return false;
    *out = value;
    return true;
}

bool tod_xml_parse_i32(const char *s, int32_t *out)
{
    if (!s || !out)
        return false;
    s = xml_skip_space(s);
    bool negative = *s == '-';
    if (negative || *s == '+')
        ++s;

    uint32_t limit = (uint32_t)INT32_MAX + (uint32_t)negative;
    uint32_t magnitude;
    if (!xml_parse_magnitude(s, limit, &magnitude))
        return false;
    if (negative)
        *out = magnitude == limit ? INT32_MIN : -(int32_t)magnitude;
    else
        *out = (int32_t)magnitude;
    return true;
}

bool tod_xml_parse_u32(const char *s, uint32_t *out)
{
    if (!s || !out)
        return false;
    s = xml_skip_space(s);
    if (*s == '+')
        ++s;
    return xml_parse_magnitude(s, UINT32_MAX, out);
}

static bool xml_match_bool(const char *s, const char *word)
{
    while (*word) {
        unsigned char c = (unsigned char)*s++;
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c + ('a' - 'A'));
        if (c != (unsigned char)*word++)
            return false;
    }
    return *xml_skip_space(s) == '\0';
}

bool tod_xml_parse_bool(const char *s, bool *out)
{
    if (!s || !out)
        return false;
    s = xml_skip_space(s);
    if (xml_match_bool(s, "true") || xml_match_bool(s, "yes") || xml_match_bool(s, "1")) {
        *out = true;
        return true;
    }
    if (xml_match_bool(s, "false") || xml_match_bool(s, "no") || xml_match_bool(s, "0")) {
        *out = false;
        return true;
    }
    return false;
}

static const char *xml_single_text(const tod_xml_doc *doc, uint32_t node)
{
    return tod_xml_node_text_count(doc, node) == 1u ? tod_xml_node_text_at(doc, node, 0u) : NULL;
}

bool tod_xml_node_text_i32(const tod_xml_doc *doc, uint32_t node, int32_t *out)
{
    return tod_xml_parse_i32(xml_single_text(doc, node), out);
}

bool tod_xml_node_text_u32(const tod_xml_doc *doc, uint32_t node, uint32_t *out)
{
    return tod_xml_parse_u32(xml_single_text(doc, node), out);
}

bool tod_xml_node_text_bool(const tod_xml_doc *doc, uint32_t node, bool *out)
{
    return tod_xml_parse_bool(xml_single_text(doc, node), out);
}

bool tod_xml_node_attr_i32(const tod_xml_doc *doc, uint32_t node, const char *key, int32_t *out)
{
    return tod_xml_parse_i32(tod_xml_node_attr(doc, node, key), out);
}

bool tod_xml_node_attr_u32(const tod_xml_doc *doc, uint32_t node, const char *key, uint32_t *out)
{
    return tod_xml_parse_u32(tod_xml_node_attr(doc, node, key), out);
}

bool tod_xml_node_attr_bool(const tod_xml_doc *doc, uint32_t node, const char *key, bool *out)
{
    return tod_xml_parse_bool(tod_xml_node_attr(doc, node, key), out);
}

tod_xml_bin_status tod_xml_bin_load_vfs(const tod_vfs *vfs, const char *path,
                                        tod_xml_doc **out_doc)
{
    if (!out_doc)
        return TOD_XML_BIN_ERR_ARG;
    *out_doc = NULL;
    if (!vfs || !path || !*path)
        return TOD_XML_BIN_ERR_ARG;

    uint8_t *data = NULL;
    size_t len = 0;
    switch (tod_vfs_read_all(vfs, path, TOD_XML_BIN_MAX_WIRE_BYTES, &data, &len)) {
    case TOD_VFS_OK:
        break;
    case TOD_VFS_ERR_LIMIT:
        return TOD_XML_BIN_ERR_LIMIT;
    case TOD_VFS_ERR_NOMEM:
        return TOD_XML_BIN_ERR_NOMEM;
    default:
        return TOD_XML_BIN_ERR_VFS;
    }

    tod_xml_bin_status result = tod_xml_bin_parse(data, len, out_doc);
    free(data);
    return result;
}

typedef struct {
    uint32_t node;
    uint16_t depth;
} xml_frame;

static tod_xml_bin_status xml_parse_doc(const uint8_t *data, size_t len, bool build_dom,
                                        tod_xml_doc **out_doc, tod_xml_bin_encoding *out_enc)
{
    if (out_doc)
        *out_doc = NULL;
    if (!data || (build_dom && !out_doc))
        return TOD_XML_BIN_ERR_ARG;
    if (len == 0u)
        return TOD_XML_BIN_ERR_FORMAT;
    if (len > TOD_XML_BIN_MAX_WIRE_BYTES)
        return TOD_XML_BIN_ERR_LIMIT;

    tod_xml_bin_encoding enc = TOD_XML_BIN_ENC_ANSI;
    const uint8_t *stream_src = data;
    size_t stream_len = len;
    if (len >= 4u && data[0] == 0u && data[1] == 0u &&
        data[2] == 0u && data[3] == 0u) {
        enc = TOD_XML_BIN_ENC_UTF16LE;
        stream_src += 4u;
        stream_len -= 4u;
    } else if (data[0] == 0u) {
        return TOD_XML_BIN_ERR_FORMAT;
    }
    if (stream_len < 2u) return TOD_XML_BIN_ERR_FORMAT;
    tod_lot_stream *stream = NULL;
    tod_xml_bin_status status = xml_map_lot_status(
        tod_lot_stream_open(stream_src, stream_len, TOD_XML_BIN_MAX_DECOMP_BYTES, &stream));
    if (status != TOD_XML_BIN_OK)
        return status;

    xml_parse_ctx ctx = {.stream = stream, .enc = enc};
    size_t sp = 0, stack_cap = 256u;
    xml_frame *stack = malloc(stack_cap * sizeof(*stack));
    tod_xml_doc *doc = NULL;
    status = TOD_XML_BIN_ERR_NOMEM;
    if (!stack)
        goto cleanup;
    if (build_dom) {
        doc = calloc(1, sizeof(*doc));
        if (!doc)
            goto cleanup;
        doc->encoding = enc;
    }

    ctx.doc = doc;
    uint32_t cur_parent = TOD_XML_BIN_NO_INDEX, prev_sib = TOD_XML_BIN_NO_INDEX;
    size_t cur_depth = 0;
    bool parsing_node = true;
    do {
        while (parsing_node) {
            if (ctx.node_count >= TOD_XML_BIN_MAX_NODES)
                goto limit_error;
            uint32_t name_off;
            status = ctx_read_str(&ctx, STR_ELEM_NAME, &name_off);
            if (status != TOD_XML_BIN_OK)
                goto cleanup;
            uint32_t idx = (uint32_t)ctx.node_count++;

            uint8_t count_bytes[4];
            status = ctx_read_bytes(&ctx, count_bytes, sizeof(count_bytes));
            if (status != TOD_XML_BIN_OK)
                goto cleanup;
            uint32_t attr_count = xml_u32le(count_bytes);
            if (attr_count > TOD_XML_BIN_MAX_ATTRS_PER_NODE ||
                attr_count > TOD_XML_BIN_MAX_ATTRS - ctx.attr_count)
                goto limit_error;
            uint32_t first_attr = (uint32_t)ctx.attr_count;
            if (doc) {
                status = xml_grow_nodes(doc, idx + 1u);
                if (status != TOD_XML_BIN_OK)
                    goto cleanup;
                status = xml_grow_attrs(doc, ctx.attr_count + attr_count);
                if (status != TOD_XML_BIN_OK)
                    goto cleanup;
            }
            for (uint32_t i = 0; i < attr_count; ++i) {
                uint32_t key_off, val_off;
                status = ctx_read_str(&ctx, STR_ATTR_KEY, &key_off);
                if (status != TOD_XML_BIN_OK)
                    goto cleanup;
                status = ctx_read_str(&ctx, STR_VALUE, &val_off);
                if (status != TOD_XML_BIN_OK)
                    goto cleanup;
                if (doc)
                    doc->attrs[ctx.attr_count] = (tod_xml_attr){key_off, val_off};
                ++ctx.attr_count;
            }

            status = ctx_read_bytes(&ctx, count_bytes, sizeof(count_bytes));
            if (status != TOD_XML_BIN_OK)
                goto cleanup;
            uint32_t text_count = xml_u32le(count_bytes);
            if (text_count > TOD_XML_BIN_MAX_TEXTS_PER_NODE ||
                text_count > TOD_XML_BIN_MAX_TEXTS - ctx.text_count)
                goto limit_error;
            uint32_t first_text = (uint32_t)ctx.text_count;
            if (doc) {
                status = xml_grow_texts(doc, ctx.text_count + text_count);
                if (status != TOD_XML_BIN_OK)
                    goto cleanup;
            }
            for (uint32_t i = 0; i < text_count; ++i) {
                uint32_t text_off;
                status = ctx_read_str(&ctx, STR_VALUE, &text_off);
                if (status != TOD_XML_BIN_OK)
                    goto cleanup;
                if (doc)
                    doc->texts[ctx.text_count] = text_off;
                ++ctx.text_count;
            }

            uint8_t has_sib;
            status = ctx_read_bytes(&ctx, &has_sib, 1u);
            if (status != TOD_XML_BIN_OK)
                goto cleanup;
            if (has_sib > 1u || (cur_depth == 0u && has_sib != 0u))
                goto format_error;

            if (doc) {
                doc->nodes[idx] = (tod_xml_node){
                    .name_off = name_off,
                    .parent = cur_parent,
                    .first_child = TOD_XML_BIN_NO_INDEX,
                    .last_child = TOD_XML_BIN_NO_INDEX,
                    .next_sibling = TOD_XML_BIN_NO_INDEX,
                    .first_attr = first_attr,
                    .attr_count = attr_count,
                    .first_text = first_text,
                    .text_count = text_count,
                };
                if (prev_sib != TOD_XML_BIN_NO_INDEX)
                    doc->nodes[prev_sib].next_sibling = idx;
                else if (cur_parent != TOD_XML_BIN_NO_INDEX)
                    doc->nodes[cur_parent].first_child = idx;
                if (cur_parent != TOD_XML_BIN_NO_INDEX)
                    doc->nodes[cur_parent].last_child = idx;
                doc->node_count = ctx.node_count;
                doc->attr_count = ctx.attr_count;
                doc->text_count = ctx.text_count;
            }

            if (sp == stack_cap) {
                void *storage = stack;
                status = xml_grow(&storage, &stack_cap, sp + 1u,
                                  TOD_XML_BIN_MAX_NODES, sizeof(*stack));
                if (status != TOD_XML_BIN_OK)
                    goto cleanup;
                stack = storage;
            }
            stack[sp++] = (xml_frame){idx, (uint16_t)cur_depth};
            parsing_node = has_sib == 1u;
            if (parsing_node)
                prev_sib = idx;
        }

        /* Child flags follow the sibling records in reverse order. */
        while (sp > 0u) {
            xml_frame frame = stack[--sp];
            uint8_t has_child;
            status = ctx_read_bytes(&ctx, &has_child, 1u);
            if (status != TOD_XML_BIN_OK)
                goto cleanup;
            if (has_child > 1u)
                goto format_error;
            if (has_child == 1u) {
                if (frame.depth >= TOD_XML_BIN_MAX_DEPTH)
                    goto limit_error;
                cur_parent = frame.node;
                cur_depth = (size_t)frame.depth + 1u;
                prev_sib = TOD_XML_BIN_NO_INDEX;
                parsing_node = true;
                break;
            }
        }
    } while (parsing_node);

    status = xml_map_lot_status(tod_lot_stream_finish(ctx.stream));
    goto cleanup;

format_error:
    status = TOD_XML_BIN_ERR_FORMAT;
    goto cleanup;
limit_error:
    status = TOD_XML_BIN_ERR_LIMIT;
cleanup:
    free(ctx.str_buf);
    tod_lot_stream_close(stream);
    free(stack);
    if (status == TOD_XML_BIN_OK) {
        if (build_dom)
            *out_doc = doc;
        if (out_enc)
            *out_enc = enc;
    } else {
        tod_xml_doc_free(doc);
    }
    return status;
}

tod_xml_bin_status tod_xml_bin_parse(const uint8_t *data, size_t len, tod_xml_doc **out_doc)
{
    return xml_parse_doc(data, len, true, out_doc, NULL);
}

tod_xml_bin_status tod_xml_bin_validate(const uint8_t *data, size_t len,
                                        tod_xml_bin_encoding *out_enc)
{
    return xml_parse_doc(data, len, false, NULL, out_enc);
}
