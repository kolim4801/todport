/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Include the decoder so the private conversion routine can be tested directly. */
#include "fmt/bink_video.c"
#include <stdio.h>

int main(void)
{
    uint8_t y[25], u[13], v[13], a[25], out[100];
    uint32_t state = 1;
    for (unsigned trial = 0; trial < 100000; ++trial) {
        for (unsigned i = 0; i < 25; ++i) {
            state = state * 1664525u + 1013904223u; y[i] = (uint8_t)(state >> 24);
            state = state * 1664525u + 1013904223u; a[i] = (uint8_t)(state >> 24);
        }
        for (unsigned i = 0; i < 13; ++i) {
            state = state * 1664525u + 1013904223u; u[i] = (uint8_t)(state >> 24);
            state = state * 1664525u + 1013904223u; v[i] = (uint8_t)(state >> 24);
        }
        unsigned width = trial % 26;
        const uint8_t *alpha = (trial / 26) & 1 ? a : NULL;
        yuv_row(y, u, v, alpha, width, out);
        for (unsigned i = 0; i < width; ++i) {
            int c = y[i] - 16, cb = u[i / 2] - 128, cr = v[i / 2] - 128;
            if (out[4*i] != clamp((298*c + 409*cr + 128) >> 8) ||
                out[4*i+1] != clamp((298*c - 100*cb - 208*cr + 128) >> 8) ||
                out[4*i+2] != clamp((298*c + 516*cb + 128) >> 8) ||
                out[4*i+3] != (alpha ? alpha[i] : 255)) {
                fprintf(stderr, "YUV mismatch at trial %u pixel %u\n", trial, i);
                return 1;
            }
        }
    }
    return 0;
}
