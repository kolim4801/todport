/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/bink_audio.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum {
    MAX_FRAME = 4096,
    MAX_OVERLAP = MAX_FRAME / 16,
    BAND_COUNT = 25,
    QUANT_COUNT = 96
};

static const uint16_t critical_hz[BAND_COUNT] = {
    100, 200, 300, 400, 510, 630, 770, 920, 1080, 1270, 1480, 1720,
    2000, 2320, 2700, 3150, 3700, 4400, 5300, 6400, 7700, 9500,
    12000, 15500, 24500
};

static const uint8_t run_groups[16] = {
    2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15, 16, 32, 64
};

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t byte;
    unsigned bit;
    bool failed;
} bit_reader;

typedef struct {
    float re, im;
} complex_sample;

struct tod_bink_audio_dec {
    unsigned frame_len, overlap_len, num_bands;
    uint16_t sample_rate;
    uint8_t channels;
    bool version_b, use_dct, has_previous;
    float root;
    unsigned bands[BAND_COUNT + 1];
    float quant[QUANT_COUNT];
    float previous[2 * MAX_OVERLAP];
    float spectrum[MAX_FRAME];
    uint16_t reversed[MAX_FRAME];
    complex_sample twiddle[MAX_FRAME / 2];
    complex_sample time[MAX_FRAME];
};

static uint32_t read_bits(bit_reader *br, unsigned count)
{
    uint32_t value = 0;
    for (unsigned shift = 0; shift < count;) {
        if (br->byte == br->size) {
            br->failed = true;
            return 0;
        }
        unsigned take = 8 - br->bit;
        if (take > count - shift)
            take = count - shift;
        uint32_t part = (br->data[br->byte] >> br->bit) & ((1u << take) - 1);
        value |= part << shift;
        shift += take;
        br->bit += take;
        if (br->bit == 8) {
            br->bit = 0;
            ++br->byte;
        }
    }
    return value;
}

static bool align_block(bit_reader *br)
{
    size_t next = br->byte + (br->bit != 0);
    size_t padding = (4 - (next & 3)) & 3;
    if (padding > br->size - next)
        return false;
    br->byte = next + padding;
    br->bit = 0;
    return true;
}

static float read_endpoint(bit_reader *br, bool version_b)
{
    if (version_b) {
        uint32_t bits = read_bits(br, 32);
        unsigned exponent = (bits >> 23) & 255;
        uint32_t mantissa = bits & 0x7fffff;
        if (exponent == 255) {
            br->failed = true;
            return 0;
        }
        if (exponent)
            mantissa |= 0x800000;
        float value = ldexpf((float)mantissa, exponent ? (int)exponent - 150 : -149);
        return bits >> 31 ? -value : value;
    }

    int exponent = (int)read_bits(br, 5);
    float value = ldexpf((float)read_bits(br, 23), exponent - 23);
    return read_bits(br, 1) ? -value : value;
}

static bool read_spectrum(tod_bink_audio_dec *dec, bit_reader *br)
{
    float *spectrum = dec->spectrum;
    spectrum[0] = read_endpoint(br, dec->version_b) * dec->root;
    spectrum[1] = read_endpoint(br, dec->version_b) * dec->root;

    float quant[BAND_COUNT];
    for (unsigned b = 0; b < dec->num_bands; ++b) {
        unsigned index = read_bits(br, 8);
        quant[b] = dec->quant[index < QUANT_COUNT ? index : QUANT_COUNT - 1];
    }

    unsigned band = 0;
    for (unsigned i = 2; i < dec->frame_len && !br->failed;) {
        unsigned run = dec->version_b ? 16 : 8;
        if (!dec->version_b && read_bits(br, 1))
            run *= run_groups[read_bits(br, 4)];
        unsigned end = i + run;
        if (end > dec->frame_len)
            end = dec->frame_len;

        unsigned width = read_bits(br, 4);
        if (width == 0) {
            for (; i < end; ++i)
                spectrum[i] = 0.0f;
            continue;
        }
        for (; i < end && !br->failed; ++i) {
            while (i >= dec->bands[band + 1])
                ++band;
            uint32_t magnitude = read_bits(br, width);
            float value = (float)magnitude * quant[band];
            spectrum[i] = magnitude && read_bits(br, 1) ? -value : value;
        }
    }
    return !br->failed;
}

static void inverse_transform(tod_bink_audio_dec *dec)
{
    unsigned n = dec->frame_len;
    const float *spectrum = dec->spectrum;
    complex_sample *time = dec->time;
    if (dec->use_dct) {
        time[0] = (complex_sample){ 0.5f * spectrum[0], 0 };
        for (unsigned k = 1; k < n; ++k) {
            double angle = 1.5707963267948966192 * k / n;
            time[dec->reversed[k]] = (complex_sample){
                spectrum[k] * (float)cos(angle), spectrum[k] * (float)sin(angle)
            };
        }
    } else {
        time[0] = (complex_sample){ spectrum[0], 0 };
        time[dec->reversed[n / 2]] = (complex_sample){ spectrum[1], 0 };
        /* Bink's packed imaginary coefficients have the opposite sign. */
        for (unsigned k = 1; k < n / 2; ++k) {
            float re = spectrum[2 * k], im = spectrum[2 * k + 1];
            time[dec->reversed[k]] = (complex_sample){ re, -im };
            time[dec->reversed[n - k]] = (complex_sample){ re, im };
        }
    }
    for (unsigned span = 2; span <= n; span *= 2) {
        unsigned half = span / 2, stride = n / span;
        for (unsigned start = 0; start < n; start += span) {
            for (unsigned k = 0; k < half; ++k) {
                complex_sample even = time[start + k];
                complex_sample odd = time[start + k + half];
                complex_sample w = dec->twiddle[k * stride];
                float re = odd.re * w.re - odd.im * w.im;
                float im = odd.re * w.im + odd.im * w.re;
                time[start + k] = (complex_sample){ even.re + re, even.im + im };
                time[start + k + half] = (complex_sample){ even.re - re, even.im - im };
            }
        }
    }
}

tod_bink_audio_dec *tod_bink_audio_dec_create(char revision, uint16_t sample_rate,
                                             uint16_t flags)
{
    if ((!strchr("bdfghi", revision) || revision == 0) || !sample_rate)
        return NULL;

    tod_bink_audio_dec *dec = calloc(1, sizeof(*dec));
    if (!dec)
        return NULL;

    dec->channels = (flags & 0x2000) ? 2 : 1;
    dec->sample_rate = sample_rate;
    dec->version_b = revision == 'b';
    dec->use_dct = (flags & 0x1000u) != 0;

    /* Stereo RDFT codes one transform over the interleaved sample sequence. */
    unsigned frame_samples = 512;
    if (sample_rate >= 44100)
        frame_samples = 2048;
    else if (sample_rate >= 22050)
        frame_samples = 1024;
    unsigned n = frame_samples * (dec->use_dct ? 1u : dec->channels);
    dec->frame_len = n;
    dec->overlap_len = n / 16;
    dec->root = (dec->use_dct ? 1.0f : 2.0f) / (sqrtf((float)n) * 32768.0f);

    unsigned nyquist = ((uint32_t)sample_rate * (dec->use_dct ? 1u : dec->channels) + 1) / 2;
    dec->num_bands = 1;
    dec->bands[0] = 2;
    while (dec->num_bands < BAND_COUNT && critical_hz[dec->num_bands - 1] < nyquist) {
        uint32_t frequency = critical_hz[dec->num_bands - 1];
        unsigned bin = frequency * (n / 2) / nyquist;
        dec->bands[dec->num_bands++] = bin ? 2 * bin : 2;
    }
    dec->bands[dec->num_bands] = n;
    for (unsigned i = 0; i < QUANT_COUNT; ++i)
        dec->quant[i] = expf((float)i * 0.15289164787221953823f) * dec->root;

    for (unsigned i = 1; i < n; ++i)
        dec->reversed[i] = (uint16_t)((dec->reversed[i / 2] / 2) + (i & 1) * (n / 2));
    for (unsigned k = 0; k < n / 2; ++k) {
        double angle = 6.2831853071795864769 * k / n;
        dec->twiddle[k] = (complex_sample){ (float)cos(angle), (float)sin(angle) };
    }
    return dec;
}

void tod_bink_audio_dec_destroy(tod_bink_audio_dec *dec)
{
    free(dec);
}

uint8_t tod_bink_audio_dec_channels(const tod_bink_audio_dec *dec)
{
    return dec ? dec->channels : 0;
}

uint16_t tod_bink_audio_dec_rate(const tod_bink_audio_dec *dec)
{
    return dec ? dec->sample_rate : 0;
}

static int16_t to_pcm(float sample)
{
    /* The unnormalized complex inverse sums both spectral halves. */
    float pcm = sample * 16384.0f;
    if (pcm >= 32767.0f)
        return INT16_MAX;
    if (pcm <= -32768.0f)
        return INT16_MIN;
    return (int16_t)lrintf(pcm);
}

int tod_bink_audio_dec_packet_step(tod_bink_audio_dec *dec,
                                   const uint8_t *pkt, size_t pkt_len,
                                   tod_bink_audio_cursor *cursor, size_t max_blocks,
                                   int16_t *out_pcm, size_t out_cap_samples,
                                   size_t *out_samples, size_t *out_blocks_done)
{
    if (!out_samples || !out_blocks_done) return -1;
    *out_samples = 0;
    *out_blocks_done = 0;
    if (!dec || !pkt || pkt_len < 4 || !cursor) return -1;
    uint32_t bytes = (uint32_t)pkt[0] | (uint32_t)pkt[1] << 8 |
                     (uint32_t)pkt[2] << 16 | (uint32_t)pkt[3] << 24;
    if (bytes % (2u * dec->channels)) return -1;
    if (!cursor->started) {
        *cursor = (tod_bink_audio_cursor){ .expected_bytes = bytes, .started = true };
    } else if (cursor->expected_bytes != bytes || cursor->produced_bytes > bytes ||
               cursor->produced_bytes % (2u * dec->channels)) {
        return -1;
    }
    if (cursor->produced_bytes == bytes) return 1;
    if (cursor->bit_pos / 8 > pkt_len - 4 ||
        (cursor->bit_pos / 8 == pkt_len - 4 && cursor->bit_pos % 8)) return -1;
    bit_reader br = { .data = pkt + 4, .size = pkt_len - 4,
                      .byte = cursor->bit_pos / 8, .bit = (unsigned)(cursor->bit_pos % 8) };
    unsigned overlap = dec->overlap_len;
    unsigned block = dec->frame_len - overlap;
    unsigned transforms = dec->use_dct ? dec->channels : 1;
    unsigned block_samples = block * transforms;
    size_t written = 0, blocks = 0;
    while (cursor->produced_bytes < bytes && max_blocks - blocks >= transforms) {
        size_t remaining = (bytes - cursor->produced_bytes) / 2;
        unsigned count = remaining < block_samples ? (unsigned)remaining : block_samples;
        if (count > out_cap_samples - written || !out_pcm) break;
        float previous[2 * MAX_OVERLAP];
        bool has_previous = dec->has_previous;
        if (has_previous)
            memcpy(previous, dec->previous, overlap * transforms * sizeof(*previous));
        if (dec->use_dct) (void)read_bits(&br, 2);
        for (unsigned channel = 0; channel < transforms; ++channel) {
            if (br.size - br.byte < 4 || !read_spectrum(dec, &br)) return -1;
            inverse_transform(dec);
            for (unsigned i = 0; i < block; ++i) {
                unsigned output = i * transforms + channel;
                if (output >= count) break;
                unsigned pos = dec->use_dct ? (i & 1 ? dec->frame_len - 1 - i / 2 : i / 2) : i;
                float value = dec->time[pos].re;
                if (has_previous && i < overlap)
                    value = (previous[channel * overlap + i] * (overlap - i) + value * i) / overlap;
                out_pcm[written + output] = to_pcm(value);
            }
            for (unsigned i = 0; i < overlap; ++i) {
                unsigned sample = block + i;
                unsigned pos = dec->use_dct ? (sample & 1 ? dec->frame_len - 1 - sample / 2 : sample / 2) : sample;
                previous[channel * overlap + i] = dec->time[pos].re;
            }
        }
        if (!align_block(&br) || br.byte > SIZE_MAX / 8) return -1;
        memcpy(dec->previous, previous, overlap * transforms * sizeof(*previous));
        dec->has_previous = true;
        written += count;
        blocks += transforms;
        cursor->produced_bytes += (size_t)count * 2;
        cursor->bit_pos = br.byte * 8;
    }
    *out_samples = written;
    *out_blocks_done = blocks;
    return cursor->produced_bytes == bytes ? 1 : 0;
}

bool tod_bink_audio_dec_packet(tod_bink_audio_dec *dec,
                               const uint8_t *pkt, size_t pkt_len,
                               int16_t *out_pcm, size_t out_cap_samples,
                               size_t *out_samples)
{
    if (!out_samples) return false;
    *out_samples = 0;
    if (!dec || !pkt || pkt_len < 4) return false;
    uint32_t bytes = (uint32_t)pkt[0] | (uint32_t)pkt[1] << 8 |
                     (uint32_t)pkt[2] << 16 | (uint32_t)pkt[3] << 24;
    if (bytes / 2 > out_cap_samples) return false;
    float previous[2 * MAX_OVERLAP];
    memcpy(previous, dec->previous, sizeof(previous));
    bool has_previous = dec->has_previous;
    tod_bink_audio_cursor cursor = {0};
    size_t blocks;
    int result = tod_bink_audio_dec_packet_step(dec, pkt, pkt_len, &cursor, SIZE_MAX,
                                                out_pcm, out_cap_samples, out_samples, &blocks);
    if (result != 1) {
        memcpy(dec->previous, previous, sizeof(previous));
        dec->has_previous = has_previous;
        *out_samples = 0;
        return false;
    }
    return true;
}
