/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "fmt/bink.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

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
    tod_bink_info info; bool decoder; uint8_t *first; size_t frame_bytes;
#ifndef _WIN32
    int fd; pid_t pid; char *path;
#endif
};
#ifndef _WIN32
static void reap_child(pid_t pid) {
    if (pid <= 0) return;
    int signals[] = {SIGTERM, SIGKILL};
    for (size_t phase = 0; phase < 2; ++phase) {
        kill(pid, signals[phase]);
        for (int j = 0; j < 20; ++j) {
            pid_t res = waitpid(pid, NULL, WNOHANG);
            if (res == pid || (res < 0 && errno != EINTR)) return;
            nanosleep(&(struct timespec){0, 5000000L}, NULL);
        }
    }
}

static bool read_frame(int fd, uint8_t *buf, size_t size, int timeout_ms) {
    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) return false;
    size_t done = 0;
    while (done < size) {
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return false;
        int64_t elapsed_ns = (int64_t)(now.tv_sec - start.tv_sec) * 1000000000LL +
                             (int64_t)now.tv_nsec - start.tv_nsec;
        if (elapsed_ns >= (int64_t)timeout_ms * 1000000LL) return false;
        int remaining_ms = (int)(((int64_t)timeout_ms * 1000000LL - elapsed_ns + 999999LL) / 1000000LL);
        struct pollfd pfd = {.fd = fd, .events = POLLIN};
        int ready = poll(&pfd, 1, remaining_ms);
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0 || !(pfd.revents & POLLIN)) return false;
        ssize_t n = read(fd, buf + done, size - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        done += (size_t)n;
    }
    return true;
}
#endif
struct tod_bink_audio_job {
    uint8_t *data;
    size_t used, cap;
    int state;
#ifndef _WIN32
    int fd;
    pid_t pid;
    char *path;
    struct timespec start;
#endif
};

void tod_bink_audio_close(tod_bink_audio_job *job) {
    if (!job) return;
#ifndef _WIN32
    if (job->fd >= 0) close(job->fd);
    reap_child(job->pid);
    if (job->path) { unlink(job->path); free(job->path); }
#endif
    free(job->data);
    free(job);
}

tod_bink_audio_job *tod_bink_audio_start(const uint8_t *buf, size_t len) {
    tod_bink_info info;
    if (!tod_bink_parse(buf, len, &info)) return NULL;
    bool has_audio = info.audio_track_count != 0;
    tod_bink_free(&info);
    if (!has_audio) return NULL;
#ifdef _WIN32
    return NULL;
#else
    tod_bink_audio_job *job = calloc(1, sizeof(*job));
    if (!job) return NULL;
    job->fd = -1; job->pid = -1;
    const char *dir = getenv("TMPDIR");
    if (!dir || !*dir) dir = "/tmp";
    size_t dl = strlen(dir);
    if (dl > SIZE_MAX - 20 || !(job->path = malloc(dl + 20))) goto fail;
    memcpy(job->path, dir, dl); memcpy(job->path + dl, "/tod-bink-XXXXXX", 17);
    int tmp = mkstemp(job->path);
    if (tmp < 0) goto fail;
    size_t written = 0;
    while (written < len) {
        ssize_t n = write(tmp, buf + written, len - written);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        written += (size_t)n;
    }
    int closed = close(tmp);
    int fds[2];
    if (closed != 0 || written != len || pipe(fds) != 0) goto fail;
    int flags = fcntl(fds[0], F_GETFL);
    if (flags < 0 || fcntl(fds[0], F_SETFL, flags | O_NONBLOCK) < 0 ||
        clock_gettime(CLOCK_MONOTONIC, &job->start) != 0) {
        close(fds[0]); close(fds[1]); goto fail;
    }
    job->pid = fork();
    if (job->pid == 0) {
        close(fds[0]);
        if (dup2(fds[1], STDOUT_FILENO) < 0) _exit(127);
        close(fds[1]);
        int nullfd = open("/dev/null", O_WRONLY);
        if (nullfd < 0 || dup2(nullfd, STDERR_FILENO) < 0) _exit(127);
        if (nullfd != STDERR_FILENO) close(nullfd);
        execlp("ffmpeg", "ffmpeg", "-v", "quiet", "-i", job->path, "-vn", "-ac", "2", "-ar", "44100", "-f", "wav", "pipe:1", (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    job->fd = fds[0];
    if (job->pid < 0) goto fail;
    return job;
fail:
    tod_bink_audio_close(job);
    return NULL;
#endif
}

int tod_bink_audio_step(tod_bink_audio_job *job) {
    if (!job) return -1;
#ifdef _WIN32
    return -1;
#else
    if (job->state) return job->state;
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
        (int64_t)(now.tv_sec - job->start.tv_sec) * 1000000000LL +
        now.tv_nsec - job->start.tv_nsec >= 8000000000LL) return job->state = -1;
    const size_t limit = 128u * 1024u * 1024u;
    size_t budget = 512u * 1024u;
    while (budget) {
        uint8_t extra;
        if (job->used == job->cap && job->used < limit) {
            size_t next = job->cap ? job->cap * 2 : 65536u;
            if (next > limit) next = limit;
            uint8_t *grown = realloc(job->data, next);
            if (!grown) return job->state = -1;
            job->data = grown; job->cap = next;
        }
        size_t available = job->cap - job->used;
        if (available > budget) available = budget;
        ssize_t n = read(job->fd, available ? job->data + job->used : &extra,
                         available ? available : 1);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 0;
        if (n < 0 || (n > 0 && !available)) return job->state = -1;
        if (!n) {
            close(job->fd); job->fd = -1;
            reap_child(job->pid); job->pid = -1;
            unlink(job->path); free(job->path); job->path = NULL;
            if (job->used < 44 || memcmp(job->data, "RIFF", 4)) return job->state = -1;
            if (le32(job->data + 4) == UINT32_MAX) {
                uint32_t size = (uint32_t)(job->used - 8);
                for (size_t j = 0; j < 4; ++j) job->data[4 + j] = (uint8_t)(size >> (8 * j));
            }
            for (size_t pos = 12; pos + 8 <= job->used;) {
                uint32_t size = le32(job->data + pos + 4);
                if (!memcmp(job->data + pos, "data", 4) && size == UINT32_MAX) {
                    size = (uint32_t)(job->used - pos - 8);
                    for (size_t j = 0; j < 4; ++j) job->data[pos + 4 + j] = (uint8_t)(size >> (8 * j));
                    break;
                }
                if ((size_t)size > job->used - pos - 8) break;
                pos += 8 + (size_t)size + (size & 1u);
            }
            return job->state = 1;
        }
        job->used += (size_t)n; budget -= (size_t)n;
    }
    return 0;
#endif
}

bool tod_bink_audio_take_wav(tod_bink_audio_job *job, uint8_t **out_wav, size_t *out_len) {
    if (!job || job->state != 1 || !job->data || !out_wav || !out_len) return false;
    *out_wav = job->data; *out_len = job->used;
    job->data = NULL; job->used = job->cap = 0;
    return true;
}
tod_bink_player *tod_bink_player_open(const uint8_t *buf, size_t len) {
    tod_bink_player *p=calloc(1,sizeof(*p)); if (!p) return NULL;
#ifndef _WIN32
    p->fd=-1; p->pid=-1;
#endif
    if (!tod_bink_parse(buf,len,&p->info)) { free(p); return NULL; }
    p->frame_bytes=(size_t)p->info.width*p->info.height*4;
#ifndef _WIN32
    const char *dir=getenv("TMPDIR"); if (!dir || !*dir) dir="/tmp";
    size_t dl=strlen(dir); if (dl > SIZE_MAX-20) return p;
    p->path=malloc(dl+20); if (!p->path) return p;
    memcpy(p->path,dir,dl); memcpy(p->path+dl,"/tod-bink-XXXXXX",17);
    int tmp=mkstemp(p->path); if (tmp<0) { free(p->path); p->path=NULL; return p; }
    size_t done=0; while (done<len) { ssize_t n=write(tmp,buf+done,len-done); if (n<0 && errno==EINTR) continue; if (n<=0) break; done+=(size_t)n; }
    if (close(tmp)!=0 || done!=len) { unlink(p->path); free(p->path); p->path=NULL; return p; }
    int fds[2]; if (pipe(fds)!=0) { unlink(p->path); free(p->path); p->path=NULL; return p; }
    p->pid=fork();
    if (p->pid==0) { close(fds[0]); if (dup2(fds[1],STDOUT_FILENO)<0) _exit(127); close(fds[1]); int nullfd=open("/dev/null",O_WRONLY); if (nullfd<0 || dup2(nullfd,STDERR_FILENO)<0) _exit(127); if (nullfd!=STDERR_FILENO) close(nullfd); execlp("ffmpeg","ffmpeg","-v","quiet","-i",p->path,"-an","-f","rawvideo","-pix_fmt","rgba","pipe:1",(char *)NULL); _exit(127); }
    close(fds[1]); if (p->pid<0) { close(fds[0]); unlink(p->path); free(p->path); p->path=NULL; return p; }
    p->fd=fds[0]; p->first=malloc(p->frame_bytes);
    if (p->first && read_frame(p->fd,p->first,p->frame_bytes,500)) p->decoder=true;
    else { free(p->first); p->first=NULL; close(p->fd); p->fd=-1; reap_child(p->pid); p->pid=-1; unlink(p->path); free(p->path); p->path=NULL; }
#endif
    return p;
}
bool tod_bink_player_next_rgba(tod_bink_player *p, uint8_t *out, size_t cap, uint32_t *w, uint32_t *h) {
    if (!p || !p->decoder || !out || cap<p->frame_bytes) return false;
    if (p->first) { memcpy(out,p->first,p->frame_bytes); free(p->first); p->first=NULL; }
#ifndef _WIN32
    else if (!read_frame(p->fd,out,p->frame_bytes,250)) return false;
#else
    else return false;
#endif
    if (w) *w=p->info.width;
    if (h) *h=p->info.height;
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
#ifndef _WIN32
    if (p->fd>=0) close(p->fd);
    reap_child(p->pid);
    if (p->path) { unlink(p->path); free(p->path); }
#endif
    free(p->first); tod_bink_free(&p->info); free(p);
}
