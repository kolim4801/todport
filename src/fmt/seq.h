#ifndef TOD_FMT_SEQ_H
#define TOD_FMT_SEQ_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { TOD_SEQ_MAX_LINES = 64 };
typedef struct { char key[48]; char text[200]; char wav_path[128]; } tod_seq_line;
typedef struct { tod_seq_line lines[TOD_SEQ_MAX_LINES]; size_t count; } tod_seq_table;
bool tod_seq_parse(const uint8_t *buf, size_t len, tod_seq_table *out);
const tod_seq_line *tod_seq_find(const tod_seq_table *t, const char *substr);
#endif
