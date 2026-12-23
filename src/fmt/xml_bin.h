/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TOD_XML_BIN_H
#define TOD_XML_BIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vfs/vfs.h"

#define TOD_XML_BIN_MAX_WIRE_BYTES (4u * 1024u * 1024u)
#define TOD_XML_BIN_MAX_DECOMP_BYTES (8u * 1024u * 1024u)
#define TOD_XML_BIN_MAX_NODES 65536u
#define TOD_XML_BIN_MAX_DEPTH 64u
#define TOD_XML_BIN_MAX_ATTRS 262144u
#define TOD_XML_BIN_MAX_ATTRS_PER_NODE 1024u
#define TOD_XML_BIN_MAX_TEXTS 131072u
#define TOD_XML_BIN_MAX_TEXTS_PER_NODE 1024u
#define TOD_XML_BIN_MAX_STRING_BYTES 65534u
#define TOD_XML_BIN_MAX_UTF8_BYTES (16u * 1024u * 1024u)
#define TOD_XML_BIN_NO_INDEX UINT32_MAX

typedef enum tod_xml_bin_status {
    TOD_XML_BIN_OK = 0,
    TOD_XML_BIN_ERR_ARG,
    TOD_XML_BIN_ERR_FORMAT,
    TOD_XML_BIN_ERR_UNSUPPORTED_CODEC,
    TOD_XML_BIN_ERR_CORRUPT_DATA,
    TOD_XML_BIN_ERR_ENCODING,
    TOD_XML_BIN_ERR_LIMIT,
    TOD_XML_BIN_ERR_NOMEM,
    TOD_XML_BIN_ERR_VFS
} tod_xml_bin_status;

typedef enum tod_xml_bin_encoding {
    TOD_XML_BIN_ENC_ANSI = 0,
    TOD_XML_BIN_ENC_UTF16LE = 1
} tod_xml_bin_encoding;

typedef struct tod_xml_doc tod_xml_doc;

const char *tod_xml_bin_status_str(tod_xml_bin_status status);
tod_xml_bin_status tod_xml_bin_parse(const uint8_t *data, size_t len, tod_xml_doc **out_doc);
tod_xml_bin_status tod_xml_bin_validate(const uint8_t *data, size_t len,
                                        tod_xml_bin_encoding *out_enc);
tod_xml_bin_status tod_xml_bin_load_vfs(const tod_vfs *vfs, const char *path,
                                        tod_xml_doc **out_doc);
void tod_xml_doc_free(tod_xml_doc *doc);

tod_xml_bin_encoding tod_xml_doc_encoding(const tod_xml_doc *doc);
size_t tod_xml_doc_node_count(const tod_xml_doc *doc);
uint32_t tod_xml_doc_root(const tod_xml_doc *doc);

const char *tod_xml_node_name(const tod_xml_doc *doc, uint32_t node);
uint32_t tod_xml_node_parent(const tod_xml_doc *doc, uint32_t node);
uint32_t tod_xml_node_first_child(const tod_xml_doc *doc, uint32_t node);
uint32_t tod_xml_node_next_sibling(const tod_xml_doc *doc, uint32_t node);
uint32_t tod_xml_node_find_child(const tod_xml_doc *doc, uint32_t parent, const char *name);
uint32_t tod_xml_node_next_child_named(const tod_xml_doc *doc, uint32_t prev_child,
                                       const char *name);

size_t tod_xml_node_attr_count(const tod_xml_doc *doc, uint32_t node);
bool tod_xml_node_attr_at(const tod_xml_doc *doc, uint32_t node, size_t index,
                          const char **out_key, const char **out_val);
const char *tod_xml_node_attr(const tod_xml_doc *doc, uint32_t node, const char *key);

size_t tod_xml_node_text_count(const tod_xml_doc *doc, uint32_t node);
const char *tod_xml_node_text_at(const tod_xml_doc *doc, uint32_t node, size_t index);
/* Returns the first text fragment or NULL if text_count == 0. */
const char *tod_xml_node_text(const tod_xml_doc *doc, uint32_t node);

bool tod_xml_parse_i32(const char *s, int32_t *out);
bool tod_xml_parse_u32(const char *s, uint32_t *out);
bool tod_xml_parse_bool(const char *s, bool *out);
/* Requires text_count == 1; nodes with zero or multiple fragments return false. */
bool tod_xml_node_text_i32(const tod_xml_doc *doc, uint32_t node, int32_t *out);
bool tod_xml_node_text_u32(const tod_xml_doc *doc, uint32_t node, uint32_t *out);
bool tod_xml_node_text_bool(const tod_xml_doc *doc, uint32_t node, bool *out);
bool tod_xml_node_attr_i32(const tod_xml_doc *doc, uint32_t node, const char *key, int32_t *out);
bool tod_xml_node_attr_u32(const tod_xml_doc *doc, uint32_t node, const char *key, uint32_t *out);
bool tod_xml_node_attr_bool(const tod_xml_doc *doc, uint32_t node, const char *key, bool *out);

#endif
