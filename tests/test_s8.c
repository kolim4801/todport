/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/fmt.h"
#include "fmt/s8.h"
#include "platform/platform.h"
#include "vfs/lot.h"
#include "vfs/vfs.h"

#include <errno.h>
#include <inttypes.h>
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

typedef struct sbuf {
    uint8_t *data;
    size_t len;
    size_t cap;
} sbuf;

static void push(sbuf *b, const void *data, size_t len)
{
    if (len == 0)
        return;
    if (len > SIZE_MAX - b->len)
        abort();
    size_t need = b->len + len;
    if (need > b->cap) {
        size_t cap = b->cap ? b->cap : 64u;
        while (cap < need)
            cap = cap <= SIZE_MAX / 2u ? cap * 2u : need;
        uint8_t *grown = realloc(b->data, cap);
        if (!grown)
            abort();
        b->data = grown;
        b->cap = cap;
    }
    memcpy(b->data + b->len, data, len);
    b->len = need;
}

static void u8(sbuf *b, uint8_t value)
{
    push(b, &value, 1);
}

static void u16le(sbuf *b, uint16_t value)
{
    const uint8_t bytes[] = {(uint8_t)value, (uint8_t)(value >> 8)};
    push(b, bytes, sizeof bytes);
}

static void u32le(sbuf *b, uint32_t value)
{
    u16le(b, (uint16_t)value);
    u16le(b, (uint16_t)(value >> 16));
}

static void patch_u32le(sbuf *b, size_t off, uint32_t value)
{
    if (off > b->len || b->len - off < 4u)
        abort();
    for (unsigned i = 0; i < 4u; ++i)
        b->data[off + i] = (uint8_t)(value >> (i * 8u));
}

static void patch_u16le(sbuf *b, size_t off, uint16_t value)
{
    if (off > b->len || b->len - off < 2u)
        abort();
    b->data[off] = (uint8_t)value;
    b->data[off + 1u] = (uint8_t)(value >> 8);
}

static void pad2_zero(sbuf *b)
{
    if (b->len % 2u)
        u8(b, 0);
}

static void pad4_zero(sbuf *b)
{
    pad2_zero(b);
    if (b->len % 4u)
        u16le(b, 0);
}

static void put_rect(sbuf *b, tod_s8_rect rect)
{
    u16le(b, rect.top);
    u16le(b, rect.bottom);
    u16le(b, rect.left);
    u16le(b, rect.right);
}

typedef struct s8_frame_desc {
    uint16_t cw, ch;
    tod_s8_rect rect;
    uint16_t pal_idx;
    tod_s8_mode mode;
    const uint8_t *payload;
    size_t payload_len;
} s8_frame_desc;

/* Mode 4 payloads start at the row table. Patch absolute row offsets in the
 * returned mutable buffer after the frame offsets have been assigned. */
static sbuf build_s8(tod_s8_rect bbox, uint16_t flags,
                     const tod_s8_palette *palettes, uint16_t pal_cnt,
                     const s8_frame_desc *frames, uint16_t frm_cnt)
{
    sbuf b = {0};
    push(&b, "SPR8v3.1", 8);
    u32le(&b, 0);
    put_rect(&b, bbox);
    u16le(&b, pal_cnt);
    u16le(&b, frm_cnt);
    u16le(&b, flags);
    u16le(&b, 0);
    u32le(&b, 0);
    u32le(&b, 0);
    u32le(&b, 0);

    size_t frm_tbl_off = b.len;
    patch_u32le(&b, 36, (uint32_t)frm_tbl_off);
    for (uint16_t i = 0; i < frm_cnt; ++i)
        u32le(&b, 0);

    size_t pal_tbl_off = b.len;
    patch_u32le(&b, 32, (uint32_t)pal_tbl_off);
    for (uint16_t i = 0; i < pal_cnt; ++i)
        u32le(&b, 0);

    for (uint16_t i = 0; i < pal_cnt; ++i) {
        patch_u32le(&b, pal_tbl_off + 4u * i, (uint32_t)b.len);
        for (size_t j = 0; j < TOD_S8_PALETTE_ENTRIES; ++j)
            u16le(&b, palettes[i].rgb565[j]);
    }

    for (uint16_t i = 0; i < frm_cnt; ++i) {
        const s8_frame_desc *frame = &frames[i];
        patch_u32le(&b, frm_tbl_off + 4u * i, (uint32_t)b.len);
        u16le(&b, frame->cw);
        u16le(&b, frame->ch);
        put_rect(&b, frame->rect);
        u16le(&b, 0);
        u16le(&b, frame->pal_idx);
        u8(&b, (uint8_t)frame->mode);
        if (frame->mode == TOD_S8_MODE_ALPHA_SPANS)
            pad4_zero(&b);
        push(&b, frame->payload, frame->payload_len);
        pad2_zero(&b);
    }

    if (b.len > UINT32_MAX)
        abort();
    patch_u32le(&b, 8, (uint32_t)b.len);
    return b;
}

static const uint8_t *pixel(const tod_s8_image *img, size_t x, size_t y)
{
    return img->rgba + (y * img->width + x) * 4u;
}

static bool pixel_is(const tod_s8_image *img, size_t x, size_t y,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    const uint8_t expected[] = {r, g, b, a};
    return x < img->width && y < img->height &&
           memcmp(pixel(img, x, y), expected, sizeof expected) == 0;
}

static bool rect_is(tod_s8_rect actual, tod_s8_rect expected)
{
    return actual.top == expected.top && actual.bottom == expected.bottom &&
           actual.left == expected.left && actual.right == expected.right;
}

static int test_color_and_alpha(void)
{
    const struct {
        uint16_t color;
        uint8_t rgba[4];
    } colors[] = {
        {0x0000, {0, 0, 0, 173}},
        {0xffff, {255, 255, 255, 173}},
        {0xf81f, {255, 0, 255, 173}},
        {0x07e0, {0, 255, 0, 173}},
        {0x001f, {0, 0, 255, 173}},
        {0x8410, {132, 130, 132, 173}},
    };
    const uint8_t transparency[][2] = {
        {0, 255}, {1, 247}, {16, 128}, {31, 8}, {32, 0}, {255, 0},
    };

    for (size_t i = 0; i < sizeof colors / sizeof colors[0]; ++i) {
        uint8_t actual[4];
        tod_s8_rgb565_to_rgba(colors[i].color, 173, actual);
        CHECK(memcmp(actual, colors[i].rgba, sizeof actual) == 0);
    }
    for (size_t i = 0; i < sizeof transparency / sizeof transparency[0]; ++i)
        CHECK(tod_s8_transparency_to_alpha(transparency[i][0]) == transparency[i][1]);
    for (int status = TOD_S8_OK; status <= TOD_S8_ERR_VFS + 1; ++status) {
        const char *name = tod_s8_status_str((tod_s8_status)status);
        CHECK(name && *name);
    }
    return 0;
}

static int test_mode0_embedded_alpha_and_pivot(void)
{
    const uint8_t payload[] = {
        (1 << 2) | 3, 0, 1, 0x04, (16 << 2) | 1, 2, (1 << 2) | 1, 0, (2 << 2) | 2,
        (31 << 2) | 1, 1, 0x02,
        0x02,
        0x0c, (1 << 2) | 3, 0, 2, 0x02,
    };
    const tod_s8_palette pal = {{0xf81f, 0x07e0, 0x001f}};
    const s8_frame_desc frame = {
        10, 8, {1, 5, 2, 7}, 1, TOD_S8_MODE_RLE_ALPHA, payload, sizeof payload,
    };
    const tod_s8_rect bbox = {0, 8, 0, 10};
    const uint8_t expected[4][5][4] = {
        {{255, 0, 255, 255}, {0, 255, 0, 255}, {0}, {0, 0, 255, 128}, {255, 0, 255, 247}},
        {{0}, {0}, {0, 255, 0, 8}},
        {{0}},
        {{0}, {0}, {0}, {255, 0, 255, 255}, {0, 0, 255, 255}},
    };
    const uint8_t clear[4] = {0};
    sbuf wire = build_s8(bbox, TOD_S8_FLAG_ALPHA_OP, &pal, 1, &frame, 1);
    tod_s8 *sprite = NULL;
    tod_s8_frame_info info;
    tod_s8_image crop = {0}, canvas = {0};

    CHECK(wire.data[wire.len - 2u] == 0x02 && wire.data[wire.len - 1u] == 0x00);
    CHECK(tod_fmt_probe(wire.data, wire.len) == TOD_FMT_SPR8_V31);
    CHECK(tod_s8_open(wire.data, wire.len, &sprite) == TOD_S8_OK);
    free(wire.data);
    CHECK(tod_s8_validate_all(sprite) == TOD_S8_OK);
    CHECK(rect_is(tod_s8_bbox(sprite), bbox));
    CHECK(tod_s8_frame_count(sprite) == 1 && tod_s8_palette_count(sprite) == 1);
    CHECK(tod_s8_flags(sprite) == TOD_S8_FLAG_ALPHA_OP);
    CHECK(tod_s8_frame_info_get(sprite, 0, &info));
    CHECK(info.canvas_width == 10 && info.canvas_height == 8);
    CHECK(rect_is(info.rect, frame.rect));
    CHECK(info.palette_index == 1 && info.mode == TOD_S8_MODE_RLE_ALPHA);
    CHECK(tod_s8_decode_frame(sprite, 0, NULL, false, &crop) == TOD_S8_OK);
    CHECK(crop.width == 5 && crop.height == 4 && crop.rgba_size == sizeof expected);
    CHECK(crop.offset_x == 2 && crop.offset_y == 1);
    CHECK(crop.canvas_width == 10 && crop.canvas_height == 8);
    CHECK(memcmp(crop.rgba, expected, sizeof expected) == 0);
    for (size_t y = 0; y < crop.height; ++y) {
        size_t first = crop.width, last = 0;
        for (size_t x = 0; x < crop.width; ++x)
            if (pixel(&crop, x, y)[3]) {
                if (first == crop.width) first = x;
                last = x + 1;
            }
        CHECK(crop.row_min_x[y] == first && crop.row_max_x[y] == last);
    }

    CHECK(tod_s8_decode_frame(sprite, 0, NULL, true, &canvas) == TOD_S8_OK);
    CHECK(canvas.width == 10 && canvas.height == 8 && canvas.rgba_size == 320);
    CHECK(canvas.offset_x == 0 && canvas.offset_y == 0);
    for (size_t y = 0; y < canvas.height; ++y) {
        size_t first = canvas.width, last = 0;
        for (size_t x = 0; x < canvas.width; ++x) {
            const uint8_t *rgba = clear;
            if (x >= 2 && x < 7 && y >= 1 && y < 5)
                rgba = pixel(&crop, x - 2, y - 1);
            CHECK(memcmp(pixel(&canvas, x, y), rgba, 4) == 0);
            if (rgba[3]) {
                if (first == canvas.width) first = x;
                last = x + 1;
            }
        }
        CHECK(canvas.row_min_x[y] == first && canvas.row_max_x[y] == last);
    }

    tod_s8_image_free(&canvas);
    tod_s8_image_free(&crop);
    tod_s8_free(sprite);
    return 0;
}

static sbuf build_pal_file(void)
{
    const uint8_t payload[] = {0x02};
    const tod_s8_palette pal = {{[0] = 0x001f, [5] = 0xf800}};
    const s8_frame_desc frame = {
        1, 1, {0, 0, 0, 0}, 1, TOD_S8_MODE_RLE_ALPHA, payload, sizeof payload,
    };
    return build_s8((tod_s8_rect){0, 1, 0, 1}, 0, &pal, 1, &frame, 1);
}

static sbuf build_palette_sprite(const tod_s8_palette *embedded)
{
    const uint8_t payload[] = {0x03, 5, 0x02, 0x02, 0x02};
    const tod_s8_rect bbox = {0, 3, 0, 4};
    const s8_frame_desc frame = {
        4, 3, bbox, embedded ? 1 : 0, TOD_S8_MODE_RLE_ALPHA, payload, sizeof payload,
    };
    return build_s8(bbox, 0, embedded, embedded ? 1 : 0, &frame, 1);
}

static int test_external_palette_and_pal_file(void)
{
    const tod_s8_palette embedded = {{[5] = 0x07e0}};
    sbuf external_wire = build_palette_sprite(NULL);
    sbuf pal_wire = build_pal_file();
    sbuf embedded_wire = build_palette_sprite(&embedded);
    tod_s8 *external = NULL, *pal_file = NULL, *sprite = NULL;
    tod_s8_palette palette;
    tod_s8_image img = {0};

    CHECK(tod_s8_open(external_wire.data, external_wire.len, &external) == TOD_S8_OK);
    CHECK(tod_s8_palette_count(external) == 0);
    CHECK(tod_s8_decode_frame(external, 0, NULL, false, &img) == TOD_S8_ERR_NO_PALETTE);
    CHECK(tod_s8_open(pal_wire.data, pal_wire.len, &pal_file) == TOD_S8_OK);
    CHECK(tod_s8_validate_all(pal_file) == TOD_S8_OK);
    CHECK(tod_s8_palette_get(pal_file, 0, &palette));
    CHECK(palette.rgb565[0] == 0x001f && palette.rgb565[5] == 0xf800);
    CHECK(tod_s8_decode_frame(external, 0, &palette, false, &img) == TOD_S8_OK);
    CHECK(img.width == 4 && img.height == 3);
    CHECK(pixel_is(&img, 0, 0, 255, 0, 0, 255));
    tod_s8_image_free(&img);

    CHECK(tod_s8_open(embedded_wire.data, embedded_wire.len, &sprite) == TOD_S8_OK);
    CHECK(tod_s8_decode_frame(sprite, 0, NULL, false, &img) == TOD_S8_OK);
    CHECK(pixel_is(&img, 0, 0, 0, 255, 0, 255));
    CHECK(tod_s8_decode_frame(external, 0, NULL, false, &img) == TOD_S8_ERR_NO_PALETTE);
    CHECK(img.rgba != NULL && pixel_is(&img, 0, 0, 0, 255, 0, 255));
    CHECK(tod_s8_decode_frame(sprite, 99, NULL, false, &img) == TOD_S8_ERR_ARG);
    CHECK(img.rgba != NULL && pixel_is(&img, 0, 0, 0, 255, 0, 255));
    tod_s8_image_free(&img);
    CHECK(tod_s8_decode_frame(sprite, 0, &palette, false, &img) == TOD_S8_OK);
    CHECK(pixel_is(&img, 0, 0, 255, 0, 0, 255));

    tod_s8_image_free(&img);
    tod_s8_free(sprite);
    tod_s8_free(pal_file);
    tod_s8_free(external);
    free(embedded_wire.data);
    free(pal_wire.data);
    free(external_wire.data);
    return 0;
}

static int test_mode1_rle_repeat(void)
{
    /* Mode 1 opcodes: 0=skip, 1=literal(val+1), 2=EOL+skip, 3=repeat(val+2).
     * Row 0: skip 1, lit 2 (1=red, 2=green), repeat 65 (4=blue), EOL+skip 2.
     * Row 1: lit 1 (0x01, 2=green), EOL. */
    const uint8_t payload[] = {
        0x04, (1 << 2) | 1, 1, 2, (63 << 2) | 3, 4, (2 << 2) | 2,
        0x01, 2, 0x02,
    };
    const tod_s8_palette pal = {{[1] = 0xf800, [2] = 0x07e0, [4] = 0x001f}};
    const s8_frame_desc frame = {
        70, 2, {0, 2, 1, 69}, 1, TOD_S8_MODE_RLE_REPEAT, payload, sizeof payload,
    };
    sbuf wire = build_s8(frame.rect, 0, &pal, 1, &frame, 1);
    tod_s8 *sprite = NULL;
    tod_s8_image img = {0};

    CHECK(tod_s8_open(wire.data, wire.len, &sprite) == TOD_S8_OK);
    free(wire.data);
    CHECK(tod_s8_validate_all(sprite) == TOD_S8_OK);
    CHECK(tod_s8_decode_frame(sprite, 0, NULL, false, &img) == TOD_S8_OK);
    CHECK(img.width == 68 && img.height == 2 && img.offset_x == 1 && img.offset_y == 0);
    CHECK(pixel_is(&img, 0, 0, 0, 0, 0, 0));
    CHECK(pixel_is(&img, 1, 0, 255, 0, 0, 255));
    CHECK(pixel_is(&img, 2, 0, 0, 255, 0, 255));
    for (size_t x = 3; x < img.width; ++x)
        CHECK(pixel_is(&img, x, 0, 0, 0, 255, 255));
    for (size_t x = 0; x < img.width; ++x) {
        if (x == 2)
            CHECK(pixel_is(&img, x, 1, 0, 255, 0, 255));
        else
            CHECK(pixel_is(&img, x, 1, 0, 0, 0, 0));
    }

    tod_s8_image_free(&img);
    tod_s8_free(sprite);
    return 0;
}

static int test_mode4_alpha_spans(void)
{
    const tod_s8_palette pal = {{[1] = 0xf800, [2] = 0x07e0}};
    const uint8_t payload0[] = {
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, /* Row table. */
        0, 0x80, 2, 0x80, 1, 2,             /* Row 0: opaque [0, 2). */
        1, 0x80, 2, 0, 3, 0, 6, 0x80,      /* Row 2: opaque [1, 2), alpha [3, 6). */
        1, 0, 2, 16, 1, 32, 1, 0xaa,
    };
    const uint8_t payload1[] = {
        0, 0, 0, 0,                          /* Row table. */
        0, 0, 2, 0x80, 31, 2, 0, 1,         /* Row 0: alpha [0, 2). */
    };
    const s8_frame_desc frames[] = {
        {6, 3, {0, 3, 0, 6}, 1, TOD_S8_MODE_ALPHA_SPANS, payload0, sizeof payload0},
        {4, 1, {0, 1, 0, 4}, 1, TOD_S8_MODE_ALPHA_SPANS, payload1, sizeof payload1},
    };
    const uint8_t expected0[3][6][4] = {
        {{255, 0, 0, 255}, {0, 255, 0, 255}},
        {{0}},
        {{0}, {255, 0, 0, 255}, {0}, {0, 255, 0, 255}, {255, 0, 0, 128}, {0}},
    };
    const uint8_t expected1[1][4][4] = {{{0, 255, 0, 8}, {255, 0, 0, 255}}};
    enum {
        frame0_off = 564,
        rtbl0 = (frame0_off + 17 + 3) & ~3,
        row0 = rtbl0 + 12,
        row2 = row0 + 6,
        frame1_off = rtbl0 + sizeof payload0,
        rtbl1 = (frame1_off + 17 + 3) & ~3,
    };
    sbuf wire = build_s8(frames[0].rect, 0, &pal, 1, frames, 2);
    tod_s8 *sprite = NULL;
    tod_s8_image img0 = {0}, img1 = {0};

    patch_u32le(&wire, rtbl0, row0);
    patch_u32le(&wire, rtbl0 + 8, row2);
    patch_u32le(&wire, rtbl1, rtbl1 + 4);

    bool passed = frame1_off == 618 && rtbl1 == frame1_off + 18 &&
                  wire.data[frame1_off + 17] == 0 &&
                  tod_s8_open(wire.data, wire.len, &sprite) == TOD_S8_OK;
    free(wire.data);
    passed = passed && tod_s8_validate_all(sprite) == TOD_S8_OK &&
             tod_s8_decode_frame(sprite, 0, NULL, false, &img0) == TOD_S8_OK &&
             img0.width == 6 && img0.height == 3 && img0.rgba_size == sizeof expected0 &&
             memcmp(img0.rgba, expected0, sizeof expected0) == 0 &&
             tod_s8_decode_frame(sprite, 1, NULL, false, &img1) == TOD_S8_OK &&
             img1.width == 4 && img1.height == 1 && img1.rgba_size == sizeof expected1 &&
             memcmp(img1.rgba, expected1, sizeof expected1) == 0;

    tod_s8_image_free(&img1);
    tod_s8_image_free(&img0);
    tod_s8_free(sprite);
    CHECK(passed);
    return 0;
}

static int test_vfs_loading(void)
{
    char dir_path[512];
    char lot_path[sizeof dir_path + sizeof "/sprites.lot" - 1];
    bool created = false;
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        uint64_t nonce;
        CHECK(tod_platform_random_bytes(&nonce, sizeof nonce));
        int len = snprintf(dir_path, sizeof dir_path, TOD_TEST_TMP_DIR "/tod_s8_%016" PRIx64, nonce);
        CHECK(len >= 0 && (size_t)len < sizeof dir_path);
        if (mkdir(dir_path, 0700) == 0) {
            created = true;
            break;
        }
        CHECK(errno == EEXIST);
    }
    CHECK(created);

    const char *const names[] = {"PAL_1.s8", "Sprite.s8"};
    const sbuf entries[] = {build_pal_file(), build_palette_sprite(NULL)};
    sbuf index = {0}, archive = {0};
    tod_vfs *vfs = NULL;
    tod_s8 *pal_file = NULL, *sprite = NULL;
    tod_s8_palette palette;
    tod_s8_image img = {0};

    u32le(&index, 0xbeeffaceu);
    u32le(&index, 0);
    u32le(&index, 1);
    u8(&index, 4);
    push(&index, "Char", 4);
    u32le(&index, 2);
    for (size_t i = 0; i < sizeof entries / sizeof entries[0]; ++i) {
        size_t name_len = strlen(names[i]);
        u8(&index, (uint8_t)name_len);
        push(&index, names[i], name_len);
        u32le(&index, (uint32_t)entries[i].len);
        u32le(&index, (uint32_t)archive.len);
        u32le(&index, TOD_LOT_FLAG_RAW);
        u32le(&index, 0); /* Extra data length. */
        push(&archive, entries[i].data, entries[i].len);
        free(entries[i].data);
    }
    u32le(&index, 0); /* No subdirectories in Char. */

    /* Variant A stores the index in a single uncompressed block. */
    uint32_t count = (uint32_t)index.len - 1u;
    u8(&archive, 1);
    u32le(&archive, (count << 16) | count);
    push(&archive, index.data, index.len);
    u8(&archive, 0);
    u32le(&archive, (uint32_t)index.len + 6u);
    free(index.data);

    int len = snprintf(lot_path, sizeof lot_path, "%s/sprites.lot", dir_path);
    FILE *file = len >= 0 && (size_t)len < sizeof lot_path ? fopen(lot_path, "wbx") : NULL;
    bool wrote = false;
    bool lot_created = file != NULL;
    if (file) {
        wrote = fwrite(archive.data, 1, archive.len, file) == archive.len;
        wrote = (fclose(file) == 0) && wrote;
    }
    free(archive.data);

    bool passed = wrote &&
                  tod_vfs_init(&vfs) == TOD_VFS_OK &&
                  tod_vfs_mount_lot(vfs, lot_path, NULL) == TOD_VFS_OK &&
                  tod_s8_load_vfs(NULL, "Char/PAL_1.s8", &pal_file) == TOD_S8_ERR_ARG &&
                  tod_s8_load_vfs(vfs, NULL, &pal_file) == TOD_S8_ERR_ARG &&
                  tod_s8_load_vfs(vfs, "", &pal_file) == TOD_S8_ERR_ARG &&
                  tod_s8_load_vfs(vfs, "Char/PAL_1.s8", NULL) == TOD_S8_ERR_ARG &&
                  tod_s8_load_vfs(vfs, "Char/Missing.s8", &pal_file) == TOD_S8_ERR_VFS &&
                  tod_s8_load_vfs(vfs, "Char/PAL_1.s8", &pal_file) == TOD_S8_OK &&
                  tod_s8_load_vfs(vfs, "Char\\Sprite.s8", &sprite) == TOD_S8_OK &&
                  tod_s8_palette_get(pal_file, 0, &palette) &&
                  tod_s8_decode_frame(sprite, 0, &palette, false, &img) == TOD_S8_OK &&
                  pixel_is(&img, 0, 0, 255, 0, 0, 255);

    tod_s8_image_free(&img);
    tod_s8_free(sprite);
    tod_s8_free(pal_file);
    if (vfs)
        tod_vfs_shutdown(vfs);
    bool removed = !lot_created || unlink(lot_path) == 0;
    bool dir_removed = rmdir(dir_path) == 0;
    CHECK(passed && removed && dir_removed);
    return 0;
}

static int expect_open_err(const uint8_t *data, size_t len, tod_s8_status want)
{
    tod_s8 *s8 = NULL;
    bool passed = tod_s8_open(data, len, &s8) == want && !s8;
    if (s8)
        tod_s8_free(s8);
    CHECK(passed);
    return 0;
}

static inline int expect_frame_err(const uint8_t *data, size_t len, tod_s8_status want)
{
    tod_s8 *s8 = NULL;
    const tod_s8_palette pal = {0};
    tod_s8_image img = {0};
    tod_s8_status opened = tod_s8_open(data, len, &s8);
    bool valid = opened == TOD_S8_OK && tod_s8_validate_all(s8) == want;
    bool decoded = opened == TOD_S8_OK &&
                   tod_s8_decode_frame(s8, 0, &pal, false, &img) == want && !img.rgba;
    if (img.rgba)
        tod_s8_image_free(&img);
    if (s8)
        tod_s8_free(s8);
    CHECK(valid && decoded);
    return 0;
}

static int test_header_and_limit_errors(void)
{
    const tod_s8_status format = TOD_S8_ERR_FORMAT, limit = TOD_S8_ERR_LIMIT;
    uint8_t baseline[580] = {
        'S', 'P', 'R', '8', 'v', '3', '.', '1', 0x44, 2,
        [14] = 3, [18] = 4, [20] = 1, [22] = 1, [32] = 44, [36] = 40,
        [40] = 0x30, [41] = 2, [44] = 48,
        [560] = 4, [562] = 3, [566] = 1, [570] = 1, [574] = 1,
        [577] = 3, [578] = 0, [579] = 2,
    };
    const sbuf base = {.data = baseline, .len = sizeof baseline};
    tod_s8 *ctrl = NULL;
    CHECK(tod_s8_open(base.data, base.len, &ctrl) == TOD_S8_OK &&
          tod_s8_validate_all(ctrl) == TOD_S8_OK);
    tod_s8_free(ctrl);
    CHECK(expect_open_err(NULL, 62, TOD_S8_ERR_ARG) == 0);
    CHECK(tod_s8_open(base.data, base.len, NULL) == TOD_S8_ERR_ARG);
    CHECK(expect_open_err((const uint8_t *)"SPR8v3.1", 0, format) == 0);
    CHECK(tod_s8_validate_frame(NULL, 0) == TOD_S8_ERR_ARG);
    CHECK(tod_s8_validate_all(NULL) == TOD_S8_ERR_ARG);
    sbuf pal_wire = build_pal_file();
    tod_s8 *pal = NULL;
    tod_s8_status opened = tod_s8_open(pal_wire.data, pal_wire.len, &pal);
    tod_s8_image img = {0};
    bool frame_arg = opened == TOD_S8_OK && tod_s8_validate_frame(pal, 1) == TOD_S8_ERR_ARG;
    bool index_arg = opened == TOD_S8_OK &&
                     tod_s8_decode_frame(pal, 1, NULL, false, &img) == TOD_S8_ERR_ARG;
    bool output_arg = opened == TOD_S8_OK &&
                      tod_s8_decode_frame(pal, 0, NULL, false, NULL) == TOD_S8_ERR_ARG;
    if (img.rgba)
        tod_s8_image_free(&img);
    if (pal)
        tod_s8_free(pal);
    free(pal_wire.data);
    CHECK(frame_arg && index_arg && output_arg);

    uint8_t bytes[sizeof baseline];
    sbuf wire = {.data = bytes, .len = sizeof bytes};
    memcpy(bytes, base.data, base.len);
    CHECK(!tod_s8_probe_header((const uint8_t *)"SPR8v3.1", 8));
    CHECK(!tod_s8_probe_header(bytes, 39));
    CHECK(tod_fmt_probe("SPR8v3.1", 8) == TOD_FMT_SPR8_V31);
    CHECK(tod_fmt_probe(bytes, 39) == TOD_FMT_SPR8_V31);
    CHECK(tod_fmt_probe(bytes, TOD_S8_HEADER_BYTES) == TOD_FMT_SPR8_V31);
    patch_u16le(&wire, 14, TOD_S8_MAX_DIM + 1u);
    CHECK(tod_fmt_probe(bytes, TOD_S8_HEADER_BYTES) == TOD_FMT_UNKNOWN);
    patch_u16le(&wire, 14, 3);
    patch_u32le(&wire, 8, 581);
    CHECK(tod_fmt_probe(bytes, wire.len) == TOD_FMT_UNKNOWN);
    patch_u32le(&wire, 8, 578);
    CHECK(tod_fmt_probe(bytes, wire.len) == TOD_FMT_UNKNOWN);
    patch_u32le(&wire, 8, 580);
    patch_u16le(&wire, 26, 1);
    CHECK(tod_fmt_probe(bytes, wire.len) == TOD_FMT_UNKNOWN);
    const size_t oversized_len = TOD_S8_MAX_FILE_BYTES + 2u;
    uint8_t *oversized = malloc(oversized_len);
    CHECK(oversized);
    memcpy(oversized, base.data, base.len);
    bool unknown = tod_fmt_probe(oversized, oversized_len) == TOD_FMT_UNKNOWN;
    int open_err = expect_open_err(oversized, oversized_len, limit);
    free(oversized);
    CHECK(unknown && open_err == 0);
    CHECK(expect_open_err(base.data, base.len - 2u, format) == 0);
    CHECK(expect_open_err(base.data, base.len - 1u, format) == 0);

    const struct { size_t off; uint8_t w; uint32_t val; tod_s8_status want; } cases[] = {
        {0, 1, 'X', format}, {12, 2, 5, format}, {16, 2, 5, format},
        {20, 2, TOD_S8_MAX_PALETTES + 1u, limit}, {22, 2, 0, format},
        {22, 2, TOD_S8_MAX_FRAMES + 1u, limit}, {24, 2, 2, format},
        {26, 2, 1, format}, {28, 2, 1, format}, {30, 2, 1, format},
        {32, 4, 48, format}, {36, 4, 44, format}, {40, 4, 562, format},
        {44, 4, 50, format}, {560, 2, 0, format}, {562, 2, 0, format},
        {560, 2, TOD_S8_MAX_DIM + 1u, limit}, {562, 2, TOD_S8_MAX_DIM + 1u, limit},
        {564, 2, 4, format}, {566, 2, 4, format}, {568, 2, 5, format},
        {570, 2, 5, format}, {566, 2, 0, format}, {570, 2, 0, format},
        {14, 2, 4, format}, {18, 2, 5, format},
        {14, 2, TOD_S8_MAX_DIM + 1u, limit}, {18, 2, TOD_S8_MAX_DIM + 1u, limit},
        {572, 2, 1, format}, {574, 2, 0, format}, {574, 2, 2, format},
        {576, 1, 2, TOD_S8_ERR_UNSUPPORTED_MODE},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        memcpy(bytes, base.data, base.len);
        if (cases[i].w == 4)
            patch_u32le(&wire, cases[i].off, cases[i].val);
        else if (cases[i].w == 2)
            patch_u16le(&wire, cases[i].off, (uint16_t)cases[i].val);
        else
            bytes[cases[i].off] = (uint8_t)cases[i].val;
        CHECK(expect_open_err(bytes, wire.len, cases[i].want) == 0);
    }
    memcpy(bytes, base.data, base.len);
    patch_u16le(&wire, 24, TOD_S8_FLAG_ALPHA_OP);
    bytes[576] = TOD_S8_MODE_RLE_REPEAT;
    CHECK(expect_open_err(bytes, wire.len, format) == 0);
    bytes[576] = TOD_S8_MODE_ALPHA_SPANS;
    CHECK(expect_open_err(bytes, wire.len, format) == 0);

    sbuf no_pal = build_palette_sprite(NULL);
    patch_u16le(&no_pal, 44u + 14u, 1);
    open_err = expect_open_err(no_pal.data, no_pal.len, format);
    free(no_pal.data);
    CHECK(open_err == 0);

    uint8_t two_frames[84] = {
        'S', 'P', 'R', '8', 'v', '3', '.', '1', 84,
        [22] = 2, [32] = 48, [36] = 40, [40] = 48, [44] = 66,
        [48] = 4, [50] = 3, [65] = 2, [66] = 4, [68] = 3, [83] = 2,
    };
    sbuf two = {.data = two_frames, .len = sizeof two_frames};
    ctrl = NULL;
    CHECK(tod_s8_open(two.data, two.len, &ctrl) == TOD_S8_OK &&
          tod_s8_validate_all(ctrl) == TOD_S8_OK);
    tod_s8_free(ctrl);
    const uint32_t offsets[] = {67, 48, 64};
    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; ++i) {
        patch_u32le(&two, 44, offsets[i]);
        CHECK(expect_open_err(two.data, two.len, format) == 0);
    }
    return 0;
}

static int test_rle_error_paths(void)
{
    const tod_s8_rect empty = {0, 0, 0, 0}, full = {0, 2, 0, 4};
    const tod_s8_palette pal = {0};
    const struct {
        uint16_t flags;
        tod_s8_mode mode;
        tod_s8_rect rect;
        uint8_t data[10];
        size_t len;
    } cases[] = {
        {0, TOD_S8_MODE_RLE_ALPHA, empty, {0x00}, 1},
        {0, TOD_S8_MODE_RLE_ALPHA, empty, {0x02, 0x00, 0x00}, 3},
        {0, TOD_S8_MODE_RLE_ALPHA, full, {0x00, 0x02, 0x02}, 3},
        {0, TOD_S8_MODE_RLE_ALPHA, full, {(1u << 2) | 1u, 0, 0x02, 0x02}, 4},
        {0, TOD_S8_MODE_RLE_ALPHA, full, {0x14, 0x02, 0x02}, 3},
        {0, TOD_S8_MODE_RLE_ALPHA, full, {(5u << 2) | 2u, 0x02}, 2},
        {0, TOD_S8_MODE_RLE_ALPHA, full, {0x02, (1u << 2) | 2u}, 2},
        {0, TOD_S8_MODE_RLE_ALPHA, full, {(3u << 2) | 3u, 1, 2}, 3},
        {0, TOD_S8_MODE_RLE_ALPHA, full, {(4u << 2) | 3u, 1, 2, 3, 4, 5, 0x02, 0x02}, 8},
        {0, TOD_S8_MODE_RLE_ALPHA, full, {0x02}, 1},
        {0, TOD_S8_MODE_RLE_ALPHA, full, {0x02, 0x02, 0x00, 0x00}, 4},
        {TOD_S8_FLAG_ALPHA_OP, TOD_S8_MODE_RLE_ALPHA, full, {(0u << 2) | 1u, 0, 0x02, 0x02}, 4},
        {TOD_S8_FLAG_ALPHA_OP, TOD_S8_MODE_RLE_ALPHA, full, {(32u << 2) | 1u, 0, 0x02, 0x02}, 4},
        {TOD_S8_FLAG_ALPHA_OP, TOD_S8_MODE_RLE_ALPHA, full, {0x10, (1u << 2) | 1u, 0, 0x02, 0x02}, 5},
        {TOD_S8_FLAG_ALPHA_OP, TOD_S8_MODE_RLE_ALPHA, full, {(1u << 2) | 1u}, 1},
        {0, TOD_S8_MODE_RLE_REPEAT, full, {(3u << 2) | 3u, 1, 0x02, 0x02}, 4},
        {0, TOD_S8_MODE_RLE_REPEAT, full, {(1u << 2) | 3u}, 1},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        const s8_frame_desc f = {4, 2, cases[i].rect, 1, cases[i].mode, cases[i].data, cases[i].len};
        sbuf wire = build_s8(cases[i].rect, cases[i].flags, &pal, 1, &f, 1);
        int rc = expect_frame_err(wire.data, wire.len, TOD_S8_ERR_FORMAT);
        free(wire.data);
        CHECK(rc == 0);
    }
    const uint8_t odd_rle[] = {0x02, 0x02};
    const s8_frame_desc f = {4, 2, full, 1, TOD_S8_MODE_RLE_ALPHA, odd_rle, sizeof odd_rle};
    sbuf wire = build_s8(full, 0, &pal, 1, &f, 1);
    wire.data[wire.len - 1u] = 0xffu;
    int rc = expect_frame_err(wire.data, wire.len, TOD_S8_ERR_FORMAT);
    free(wire.data);
    CHECK(rc == 0);
    return 0;
}

static int test_mode4_error_paths(void)
{
    const tod_s8_palette pal = {0};
    const tod_s8_rect r4x2 = {0, 2, 0, 4}, r4x1 = {0, 1, 0, 4}, empty = {0, 0, 0, 0};
    const uint8_t base_m4[] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 0x80, 2, 0x80, 1, 2,
        0, 0, 1, 0x80, 0, 1,
    };
    const s8_frame_desc fbase = {4, 2, r4x2, 1, TOD_S8_MODE_ALPHA_SPANS, base_m4, sizeof base_m4};
    sbuf good = build_s8(r4x2, 0, &pal, 1, &fbase, 1);
    patch_u32le(&good, 580, 588);
    patch_u32le(&good, 584, 594);

    uint8_t mut[600];
    sbuf mw = {.data = mut, .len = sizeof mut};
    CHECK(good.len == sizeof mut);
    tod_s8 *ctrl = NULL;
    CHECK(tod_s8_open(good.data, good.len, &ctrl) == TOD_S8_OK &&
          tod_s8_validate_all(ctrl) == TOD_S8_OK);
    tod_s8_free(ctrl);

    /* Nonzero header align pad at 577, plus row-table offset errors. */
    memcpy(mut, good.data, good.len);
    mut[577] = 1;
    CHECK(expect_frame_err(mut, mw.len, TOD_S8_ERR_FORMAT) == 0);

    const uint32_t row_cases[][2] = {
        {589, 594}, {586, 594}, {590, 594}, {588, 588}, {0, 0}, {588, 596},
    };
    for (size_t i = 0; i < sizeof row_cases / sizeof row_cases[0]; ++i) {
        memcpy(mut, good.data, good.len);
        patch_u32le(&mw, 580, row_cases[i][0]);
        patch_u32le(&mw, 584, row_cases[i][1]);
        CHECK(expect_frame_err(mut, mw.len, TOD_S8_ERR_FORMAT) == 0);
    }
    free(good.data);

    /* Empty mode-4 frame with extra bytes after rtbl. */
    const uint8_t empty_extra[] = {0, 0};
    const s8_frame_desc fempty = {4, 2, empty, 1, TOD_S8_MODE_ALPHA_SPANS, empty_extra, sizeof empty_extra};
    sbuf ew = build_s8(empty, 0, &pal, 1, &fempty, 1);
    int rc = expect_frame_err(ew.data, ew.len, TOD_S8_ERR_FORMAT);
    free(ew.data);
    CHECK(rc == 0);

    /* 4x1 row span and transparency validation cases (rtbl=580, row0=584). */
    const struct { uint8_t data[18]; size_t len; } span_cases[] = {
        {{0, 0, 0, 0, 1, 0x80, 1, 0x80, 0, 0}, 10},
        {{0, 0, 0, 0, 2, 0x80, 1, 0x80, 0, 0}, 10},
        {{0, 0, 0, 0, 0, 0x80, 5, 0x80, 1, 2, 3, 4, 5, 0}, 14},
        {{0, 0, 0, 0, 0, 0x80, 3, 0, 2, 0x80, 4, 0x80, 1, 2, 3, 4, 5, 0}, 18},
        {{0, 0, 0, 0, 0, 0x80, 2, 0, 1, 2}, 10},
        {{0, 0, 0, 0, 0, 0x80, 4, 0x80, 1, 2}, 10},
        {{0, 0, 0, 0, 0, 0, 1, 0x80, 33, 1}, 10},
        {{0, 0, 0, 0, 0, 0x80, 2, 0x80, 1, 2, 0, 0}, 12},
    };
    for (size_t i = 0; i < sizeof span_cases / sizeof span_cases[0]; ++i) {
        const s8_frame_desc fs = {4, 1, r4x1, 1, TOD_S8_MODE_ALPHA_SPANS, span_cases[i].data, span_cases[i].len};
        sbuf sw = build_s8(r4x1, 0, &pal, 1, &fs, 1);
        patch_u32le(&sw, 580, 584);
        rc = expect_frame_err(sw.data, sw.len, TOD_S8_ERR_FORMAT);
        free(sw.data);
        CHECK(rc == 0);
    }
    return 0;
}

int main(void)
{
    CHECK(test_color_and_alpha() == 0);
    CHECK(test_mode0_embedded_alpha_and_pivot() == 0);
    CHECK(test_external_palette_and_pal_file() == 0);
    CHECK(test_mode1_rle_repeat() == 0);
    CHECK(test_mode4_alpha_spans() == 0);
    CHECK(test_vfs_loading() == 0);
    CHECK(test_header_and_limit_errors() == 0);
    CHECK(test_rle_error_paths() == 0);
    CHECK(test_mode4_error_paths() == 0);
    return 0;
}
