#include "fmt/seq.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static bool ident(unsigned char c)
{
    return isalnum(c) || c == '_';
}

static void copy_token(char *dst, size_t cap, const uint8_t *s, size_t n)
{
    if (n >= cap) n = cap - 1;
    memcpy(dst, s, n);
    dst[n] = '\0';
}

bool tod_seq_parse(const uint8_t *buf, size_t len, tod_seq_table *out)
{
    char keys[32][48] = {{0}}, pending[48] = "";
    size_t depth = 0, pos = 0;
    tod_seq_line line = {{0}, {0}, {0}};
    bool have_text = false, have_file = false;
    if (!out || (!buf && len)) return false;
    memset(out, 0, sizeof *out);
    while (pos < len) {
        unsigned char c = buf[pos];
        if (!c) return false;
        if (isspace(c)) { ++pos; continue; }
        if (c == '#' || (c == '/' && pos + 1 < len && buf[pos + 1] == '/')) {
            pos += c == '#' ? 1 : 2;
            while (pos < len && buf[pos] && buf[pos] != '\n') ++pos;
            continue;
        }
        if (c == '{') {
            if (depth == 32 || have_text || have_file) return false;
            memcpy(keys[depth++], pending, sizeof pending);
            pending[0] = '\0'; ++pos; continue;
        }
        if (c == '}') {
            if (!depth || have_text || have_file) return false;
            --depth;
            have_text = have_file = false;
            memset(&line, 0, sizeof line);
            pending[0] = '\0'; ++pos; continue;
        }
        if (c == '"') {
            bool closed = false;
            ++pos;
            while (pos < len) {
                c = buf[pos++];
                if (!c) return false;
                if (c == '\\' && pos < len && (buf[pos] == '"' || buf[pos] == '\\')) { ++pos; continue; }
                if (c == '"') { closed = true; break; }
            }
            if (!closed) return false;
            continue;
        }
        if (ident(c)) {
            size_t start = pos;
            while (pos < len && ident(buf[pos])) ++pos;
            char token[48];
            copy_token(token, sizeof token, buf + start, pos - start);
            if (strcmp(token, "szText") && strcmp(token, "szFile")) {
                copy_token(pending, sizeof pending, (const uint8_t *)token, strlen(token));
                continue;
            }
            while (pos < len && isspace(buf[pos])) ++pos;
            if (pos == len || buf[pos++] != '=') return false;
            while (pos < len && isspace(buf[pos])) ++pos;
            if (pos == len || buf[pos++] != '"') return false;
            char value[512]; size_t n = 0; bool closed = false;
            while (pos < len) {
                c = buf[pos++];
                if (!c) return false;
                if (c == '"') { closed = true; break; }
                if (c == '\\' && pos < len && buf[pos] == '"') { c = '"'; ++pos; }
                else if (c == '\\' && pos < len && buf[pos] == '\\') { c = '\\'; ++pos; }
                if (n + 1 < sizeof value) value[n++] = (char)c;
            }
            if (!closed) return false;
            value[n] = '\0';
            if (!strcmp(token, "szText")) {
                size_t i = 0, j = 0;
                while (i < n && j + 1 < sizeof line.text) {
                    if (value[i] == '^' && i + 1 < n && value[i + 1] >= '0' && value[i + 1] <= '9') { i += 2; continue; }
                    line.text[j++] = value[i++];
                }
                line.text[j] = '\0'; have_text = true;
            } else {
                for (size_t i = 0; i < n; ++i) if (value[i] == '\\') value[i] = '/';
                const char *p = value;
                while (*p == '/') ++p;
                const char *prefix = "quests/";
                size_t i = 0;
                while (prefix[i] && p[i] && tolower((unsigned char)p[i]) == prefix[i]) ++i;
                if (prefix[i])
                    (void)snprintf(line.wav_path, sizeof line.wav_path, "Quests/Vocals/%.*s", (int)(sizeof line.wav_path - sizeof "Quests/Vocals/"), p);
                else copy_token(line.wav_path, sizeof line.wav_path, (const uint8_t *)p, strlen(p));
                have_file = true;
            }
            if (have_text && have_file) {
                if (out->count == TOD_SEQ_MAX_LINES) return false;
                for (size_t i = depth; i > 0; --i) if (keys[i - 1][0]) { memcpy(line.key, keys[i - 1], sizeof line.key); break; }
                out->lines[out->count++] = line;
                memset(&line, 0, sizeof line); have_text = have_file = false;
            }
            continue;
        }
        ++pos;
    }
    return depth == 0 && !have_text && !have_file;
}

const tod_seq_line *tod_seq_find(const tod_seq_table *t, const char *substr)
{
    if (!t || !substr) return NULL;
    size_t count = t->count < TOD_SEQ_MAX_LINES ? t->count : TOD_SEQ_MAX_LINES;
    for (size_t i = 0; i < count; ++i)
        if (strstr(t->lines[i].key, substr) || strstr(t->lines[i].text, substr)) return &t->lines[i];
    return NULL;
}
