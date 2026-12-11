/*
 * Havenby Lantern - append-only journal.
 *
 * One record per text line, each ending in " *xxxxxxxx" (CRC-32 of the
 * text before it). A record is written with a single write() followed by
 * fsync(), so after a crash or power cut the file holds only whole records
 * plus at most one torn line, which fails its CRC and is skipped on replay.
 * Portable POSIX: runs on QNX and in the host unit tests.
 */
#ifndef LANTERN_JOURNAL_H
#define LANTERN_JOURNAL_H

#include <stddef.h>
#include <stdint.h>

#define LJOURNAL_LINE_MAX 240

typedef struct {
    int fd;
} ljournal_t;

/* Open (creating if needed) for appending. 0 on success, -1 on error. */
int ljournal_open(ljournal_t *j, const char *path);
void ljournal_close(ljournal_t *j);

/* Format, append and fsync one record. 0 on success, -1 on error. */
int ljournal_appendf(ljournal_t *j, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* Called once per valid record with the text (CRC suffix removed). */
typedef void (*ljournal_cb)(const char *record, void *arg);

/*
 * Replay every valid record in order. Returns the number of valid records,
 * or -1 if the file cannot be read (a missing file counts as 0 records).
 * *bad, when not NULL, receives the number of skipped lines.
 */
int ljournal_replay(const char *path, ljournal_cb cb, void *arg, int *bad);

uint32_t ljournal_crc32(const void *data, size_t len);

#endif
