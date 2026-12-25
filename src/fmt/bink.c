/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/bink.h"
#include "fmt/bink_video.h"
#include "fmt/bink_audio.h"
#include <stdlib.h>
#include <string.h>

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
void tod_bink_free(tod_bink_info *i) {
    if (i) { free(i->frame_offsets); free(i->keyframes); memset(i, 0, sizeof(*i)); }
}
bool tod_bink_parse(const uint8_t *b, size_t len, tod_bink_info *out) {
    tod_bink_info i = {0};
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    /* Bink 1.0b–1.0i are supported natively in pure C11 without external ffmpeg. */
    if (!b || len < 44 || memcmp(b, "BIK", 3) || !strchr("bdfghi", b[3]) || b[3] == 0) return false;
    memcpy(i.fourcc, b, 4);
    i.file_size = le32(b+4); i.frame_count = le32(b+8); i.max_frame_size = le32(b+12);
    uint32_t count2 = le32(b+16);
    i.width = le32(b+20); i.height = le32(b+24); i.fps_num = le32(b+28); i.fps_den = le32(b+32);
    i.video_flags = le32(b+36); i.audio_track_count = le32(b+40);
    if (!i.frame_count || i.frame_count > TOD_BINK_MAX_FRAMES || count2 != i.frame_count ||
        !i.width || i.width > TOD_BINK_MAX_DIM || !i.height || i.height > TOD_BINK_MAX_DIM ||
        !i.fps_num || !i.fps_den || i.audio_track_count > TOD_BINK_MAX_AUDIO) return false;
    size_t pos = 44, n = i.audio_track_count;
    size_t table = pos + 12*n;
    if (len > UINT32_MAX || table > len || (size_t)i.frame_count > (len-table)/4) return false;
    for (size_t j=0; j<n; ++j) {
        uint32_t desc = le32(b+pos+4*n+4*j);
        i.audio[j].sample_rate = (uint16_t)desc; i.audio[j].flags = (uint16_t)(desc >> 16);
        i.audio[j].track_id = le32(b+pos+8*n+4*j);
    }
    i.frame_offsets = malloc(((size_t)i.frame_count+1)*sizeof(*i.frame_offsets));
    i.keyframes = malloc((size_t)i.frame_count+1);
    if (!i.frame_offsets || !i.keyframes) { tod_bink_free(&i); return false; }
    size_t end = table + (size_t)i.frame_count*4;
    bool packed = end == (le32(b+table) & ~1u);
    if (!packed) {
        if (len-end < 4) { tod_bink_free(&i); return false; }
        end += 4;
    }
    uint32_t entries = i.frame_count + (packed ? 0u : 1u);
    for (uint32_t j=0; j<entries; ++j) {
        uint32_t raw = le32(b+table+4*(size_t)j), off = raw & ~1u;
        if (off > len || off < end || (j && off < i.frame_offsets[j-1])) { tod_bink_free(&i); return false; }
        i.frame_offsets[j] = off; i.keyframes[j] = (uint8_t)(raw & 1u);
    }
    if (packed) { i.frame_offsets[i.frame_count] = (uint32_t)len; i.keyframes[i.frame_count] = 0; }
    else if (i.frame_offsets[i.frame_count] != len) { tod_bink_free(&i); return false; }
    uint64_t duration = (uint64_t)i.frame_count * i.fps_den * 1000 / i.fps_num;
    i.duration_ms = duration > UINT32_MAX ? UINT32_MAX : (uint32_t)duration;
    *out = i; return true;
}
bool tod_bink_frame_slice(const tod_bink_info *i, const uint8_t *b, size_t len, uint32_t idx, const uint8_t **ptr, size_t *size, bool *key) {
    if (!i || !b || !ptr || !size || !key || !i->frame_offsets || !i->keyframes || idx >= i->frame_count) return false;
    uint32_t a=i->frame_offsets[idx], z=i->frame_offsets[idx+1];
    if (a > z || z > len) return false;
    *ptr=b+a; *size=z-a; *key=i->keyframes[idx] != 0; return true;
}
static unsigned char fold(unsigned char c) { return c >= 'A' && c <= 'Z' ? (unsigned char)(c+('a'-'A')) : c == '\\' ? '/' : c; }
static int pathcmp(const char *a, const char *b) {
    while (*a && fold((unsigned char)*a)==fold((unsigned char)*b)) { ++a; ++b; }
    return (int)fold((unsigned char)*a)-(int)fold((unsigned char)*b);
}
size_t tod_bink_list_vfs(const tod_vfs *vfs, char paths[][96], size_t cap) {
    if (!vfs || (!paths && cap)) return 0;
    size_t count=0;
    for (size_t j=0; j<tod_vfs_count(vfs); ++j) {
        tod_vfs_stat st;
        if (!tod_vfs_entry_at(vfs,j,&st) || !st.path) continue;
        const char *s=st.path; size_t len=strlen(s);
        if (len < 12 || len >= 96) continue;
        const char *prefix="movies/"; size_t k=0;
        while (k<7 && fold((unsigned char)s[k])==(unsigned char)prefix[k]) ++k;
        if (k!=7 || strchr(s+7,'/') || strchr(s+7,'\\') || pathcmp(s+len-4,".bik")) continue;
        size_t at=0; while (at<count && pathcmp(paths[at],s)<0) ++at;
        if (at<count && !pathcmp(paths[at],s)) continue;
        if (at>=cap) continue;
        if (count<cap) ++count;
        for (size_t q=count-1; q>at; --q) memcpy(paths[q],paths[q-1],96);
        memcpy(paths[at],s,len+1);
    }
    return count;
}
struct tod_bink_player {
    tod_bink_info info;
    uint8_t *buf;
    size_t len;
    tod_bink_video_dec *vdec;
    uint32_t next_frame;
    size_t frame_bytes;
    bool decoder;
};

struct tod_bink_audio_job {
    tod_bink_info info;
    uint8_t *src;
    size_t src_len;
    tod_bink_audio_dec *adec;
    uint32_t next_frame;
    tod_bink_audio_cursor pkt_cur;
    uint32_t steps;
    int16_t *pcm;
    size_t pcm_used, pcm_cap;
    uint8_t *wav;
    size_t wav_len;
    int state;
};

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

void tod_bink_audio_close(tod_bink_audio_job *job) {
    if (!job) return;
    tod_bink_audio_dec_destroy(job->adec);
    tod_bink_free(&job->info);
    free(job->src); free(job->pcm); free(job->wav); free(job);
}

tod_bink_audio_job *tod_bink_audio_start(const uint8_t *buf, size_t len) {
    tod_bink_audio_job *job = calloc(1, sizeof(*job));
    if (!job) return NULL;
    if (!tod_bink_parse(buf, len, &job->info) || !job->info.audio_track_count)
        goto fail;
    job->adec = tod_bink_audio_dec_create(job->info.fourcc[3],
        job->info.audio[0].sample_rate, job->info.audio[0].flags);
    if (!job->adec || !(job->src = malloc(len))) goto fail;
    memcpy(job->src, buf, len); job->src_len = len;
    return job;
fail:
    tod_bink_audio_close(job);
    return NULL;
}

int tod_bink_audio_step(tod_bink_audio_job *job) {
    const size_t limit = 64u * 1024u * 1024u;
    if (!job) return -1;
    if (job->state) return job->state;
    if (job->steps++ > 20000) return job->state = -1;
    size_t block_budget = 32;
    for (unsigned n = 0; n < 32 && job->next_frame < job->info.frame_count; ++n) {
        const uint8_t *fp; size_t len; bool key;
        if (!tod_bink_frame_slice(&job->info, job->src, job->src_len,
                                  job->next_frame, &fp, &len, &key) || len < 4)
            return job->state = -1;
        uint32_t alen = le32(fp); fp += 4; len -= 4;
        if ((size_t)alen > len) return job->state = -1;
        if (!alen) { ++job->next_frame; continue; }
        if (alen < 4) return job->state = -1;
        uint32_t bytes = le32(fp);
        if ((bytes & 1u) || job->pkt_cur.produced_bytes > bytes)
            return job->state = -1;
        size_t samples = (bytes - job->pkt_cur.produced_bytes) / 2;
        if (samples > limit - job->pcm_used) return job->state = -1;
        /* A transform produces at most 4096 samples per channel. */
        size_t chunk = block_budget * 4096u * 2u;
        if (samples > chunk) samples = chunk;
        size_t needed = job->pcm_used + samples;
        if (needed > job->pcm_cap) {
            size_t cap = job->pcm_cap ? job->pcm_cap : 4096;
            while (cap < needed) cap = cap > limit / 2 ? limit : cap * 2;
            int16_t *pcm = realloc(job->pcm, cap * sizeof(*pcm));
            if (!pcm) return job->state = -1;
            job->pcm = pcm; job->pcm_cap = cap;
        }
        size_t decoded, blocks;
        int16_t *dst = job->pcm ? job->pcm + job->pcm_used : NULL;
        int result = tod_bink_audio_dec_packet_step(job->adec, fp, alen, &job->pkt_cur,
            block_budget, dst, job->pcm_cap - job->pcm_used, &decoded, &blocks);
        if (result < 0) return job->state = -1;
        job->pcm_used += decoded;
        block_budget -= blocks;
        if (!result) return 0;
        job->pkt_cur = (tod_bink_audio_cursor){0};
        ++job->next_frame;
        if (!block_budget) return 0;
    }
    if (job->next_frame < job->info.frame_count) return 0;
    if (!job->pcm_used) return job->state = -1;
    size_t data_len = job->pcm_used * 2;
    job->wav_len = 44 + data_len;
    job->wav = malloc(job->wav_len);
    if (!job->wav) return job->state = -1;
    uint16_t channels = tod_bink_audio_dec_channels(job->adec);
    uint32_t rate = tod_bink_audio_dec_rate(job->adec);
    memcpy(job->wav, "RIFF", 4); put32(job->wav + 4, (uint32_t)(job->wav_len - 8));
    memcpy(job->wav + 8, "WAVEfmt ", 8); put32(job->wav + 16, 16);
    put16(job->wav + 20, 1); put16(job->wav + 22, channels);
    put32(job->wav + 24, rate); put32(job->wav + 28, rate * channels * 2u);
    put16(job->wav + 32, (uint16_t)(channels * 2u)); put16(job->wav + 34, 16);
    memcpy(job->wav + 36, "data", 4); put32(job->wav + 40, (uint32_t)data_len);
    for (size_t i = 0; i < job->pcm_used; ++i)
        put16(job->wav + 44 + i * 2, (uint16_t)job->pcm[i]);
    free(job->pcm); job->pcm = NULL; job->pcm_used = job->pcm_cap = 0;
    free(job->src); job->src = NULL; job->src_len = 0;
    tod_bink_audio_dec_destroy(job->adec); job->adec = NULL;
    return job->state = 1;
}

bool tod_bink_audio_take_wav(tod_bink_audio_job *job, uint8_t **out_wav, size_t *out_len) {
    if (!job || job->state != 1 || !job->wav || !out_wav || !out_len) return false;
    *out_wav = job->wav; *out_len = job->wav_len;
    job->wav = NULL; job->wav_len = 0;
    return true;
}

tod_bink_player *tod_bink_player_open(const uint8_t *buf, size_t len) {
    tod_bink_player *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    if (!tod_bink_parse(buf, len, &p->info) || !(p->buf = malloc(len))) {
        tod_bink_player_close(p); return NULL;
    }
    memcpy(p->buf, buf, len); p->len = len;
    p->frame_bytes = (size_t)p->info.width * p->info.height * 4;
    p->vdec = tod_bink_video_dec_create(p->info.fourcc[3], p->info.width,
                                         p->info.height, p->info.video_flags);
    p->decoder = p->vdec != NULL;
    return p;
}
bool tod_bink_player_next_rgba(tod_bink_player *p, uint8_t *out, size_t cap, uint32_t *w, uint32_t *h) {
    if (!p || !p->decoder || !out || cap < p->frame_bytes || p->next_frame >= p->info.frame_count) return false;
    const uint8_t *fp; size_t len; bool key;
    if (!tod_bink_frame_slice(&p->info, p->buf, p->len, p->next_frame++, &fp, &len, &key)) return false;
    for (uint32_t i = 0; i < p->info.audio_track_count; ++i) {
        if (len < 4) return false;
        uint32_t alen = le32(fp); fp += 4; len -= 4;
        if ((size_t)alen > len) return false;
        fp += alen; len -= alen;
    }
    if (!tod_bink_video_dec_frame(p->vdec, fp, len, out, cap)) return false;
    if (w) *w = p->info.width;
    if (h) *h = p->info.height;
    return true;
}
bool tod_bink_player_has_audio(const tod_bink_player *p) {
    return p && p->info.audio_track_count > 0;
}
void tod_bink_player_info(const tod_bink_player *p, uint32_t *w, uint32_t *h, uint32_t *frames, uint32_t *num, uint32_t *den, bool *decoder) {
    if (!p) return;
    if (w) *w=p->info.width;
    if (h) *h=p->info.height;
    if (frames) *frames=p->info.frame_count;
    if (num) *num=p->info.fps_num;
    if (den) *den=p->info.fps_den;
    if (decoder) *decoder=p->decoder;
}
void tod_bink_player_close(tod_bink_player *p) {
    if (!p) return;
    tod_bink_video_dec_destroy(p->vdec);
    free(p->buf); tod_bink_free(&p->info); free(p);
}
