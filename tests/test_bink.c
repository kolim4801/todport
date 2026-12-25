/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/bink.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); tod_bink_free(&info); return 1; } } while (0)
static void put32(uint8_t *p, uint32_t v) {
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static void make_bink(uint8_t b[78]) {
    memset(b,0,78); memcpy(b,"BIKf",4);
    put32(b+4,70); put32(b+8,3); put32(b+12,2); put32(b+16,3);
    put32(b+20,640); put32(b+24,480); put32(b+28,30); put32(b+32,1);
    put32(b+40,1); put32(b+44,100); put32(b+48,44100u | (0x2000u<<16)); put32(b+52,7);
    put32(b+56,73); put32(b+60,74); put32(b+64,77); put32(b+68,78);
    memcpy(b+72,"abcdef",6);
}
int main(void) {
    uint8_t b[78]; tod_bink_info info = {0}; make_bink(b);
    CHECK(tod_bink_parse(b,sizeof b,&info));
    CHECK(!strcmp(info.fourcc,"BIKf") && info.width==640 && info.height==480);
    CHECK(info.duration_ms==100 && info.audio[0].sample_rate==44100 && info.audio[0].track_id==7);
    for (uint32_t j=0; j<3; ++j) {
        const uint8_t *p; size_t len; bool key;
        CHECK(tod_bink_frame_slice(&info,b,sizeof b,j,&p,&len,&key));
        CHECK(len==2 && !memcmp(p,b+72+2*j,2) && key==(j!=1));
    }
    tod_bink_free(&info);
    b[0]='X'; CHECK(!tod_bink_parse(b,sizeof b,&info)); make_bink(b);
    CHECK(!tod_bink_parse(b,43,&info));
    put32(b+32,0); CHECK(!tod_bink_parse(b,sizeof b,&info)); make_bink(b);
    put32(b+8,0); CHECK(!tod_bink_parse(b,sizeof b,&info)); make_bink(b);
    put32(b+68,80); CHECK(!tod_bink_parse(b,sizeof b,&info)); make_bink(b);
    put32(b+60,76); put32(b+64,75); CHECK(!tod_bink_parse(b,sizeof b,&info));
    make_bink(b);
    tod_bink_player *pl = tod_bink_player_open(b, sizeof b);
    CHECK(pl != NULL);
    uint32_t w, h, frames, num, den; bool dec;
    tod_bink_player_info(pl, &w, &h, &frames, &num, &den, &dec);
    if (!(w == 640 && h == 480 && frames == 3 && num == 30 && den == 1 && dec))
        tod_bink_player_close(pl);
    CHECK(w == 640 && h == 480 && frames == 3 && num == 30 && den == 1 && dec);
    tod_bink_player_close(pl);
    tod_bink_audio_job *job = tod_bink_audio_start(b, sizeof b);
    CHECK(job != NULL);
    int status = tod_bink_audio_step(job);
    tod_bink_audio_close(job);
    CHECK(status == -1);
    uint8_t empty[72] = {0};
    memcpy(empty, "BIKf", 4);
    put32(empty + 4, 64); put32(empty + 8, 1); put32(empty + 16, 1);
    put32(empty + 20, 16); put32(empty + 24, 16);
    put32(empty + 28, 30); put32(empty + 32, 1); put32(empty + 40, 1);
    put32(empty + 48, 44100); put32(empty + 56, 64); put32(empty + 60, 72);
    job = tod_bink_audio_start(empty, sizeof empty);
    CHECK(job != NULL);
    status = tod_bink_audio_step(job);
    tod_bink_audio_close(job);
    CHECK(status == -1);
    return 0;
}
