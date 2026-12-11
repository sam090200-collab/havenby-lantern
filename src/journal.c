/*
 * Havenby Lantern - append-only journal. See journal.h.
 */
#if !defined(__QNXNTO__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* pread, fsync on non-QNX hosts */
#endif

#include "journal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

uint32_t ljournal_crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1));
        }
    }
    return ~crc;
}

int ljournal_open(ljournal_t *j, const char *path)
{
    j->fd = open(path, O_RDWR | O_CREAT | O_APPEND, 0600);
    if (j->fd == -1) {
        return -1;
    }
    /* Repair a torn tail: if the last writer died mid-record the file does
     * not end in a newline, and the next record would be glued to the
     * fragment and lost with it. Terminate the fragment first. */
    off_t size = lseek(j->fd, 0, SEEK_END);
    if (size > 0) {
        char last = '\n';
        if (pread(j->fd, &last, 1, size - 1) != 1) {
            close(j->fd);
            j->fd = -1;
            return -1;
        }
        if (last != '\n') {
            if (write(j->fd, "\n", 1) != 1 || fsync(j->fd) == -1) {
                close(j->fd);
                j->fd = -1;
                return -1;
            }
        }
    }
    return 0;
}

void ljournal_close(ljournal_t *j)
{
    if (j->fd != -1) {
        close(j->fd);
        j->fd = -1;
    }
}

int ljournal_appendf(ljournal_t *j, const char *fmt, ...)
{
    char line[LJOURNAL_LINE_MAX + 16];
    va_list ap;

    va_start(ap, fmt);
    int n = vsnprintf(line, LJOURNAL_LINE_MAX, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= LJOURNAL_LINE_MAX) {
        errno = EMSGSIZE;
        return -1;
    }
    /* A record must stay on one line. */
    for (int i = 0; i < n; i++) {
        if (line[i] == '\n' || line[i] == '\r') {
            line[i] = ' ';
        }
    }
    int m = snprintf(line + n, sizeof(line) - (size_t)n, " *%08x\n",
                     (unsigned)ljournal_crc32(line, (size_t)n));
    size_t total = (size_t)n + (size_t)m;

    /* One write() so the record lands whole or not at all (O_APPEND). */
    ssize_t w;
    do {
        w = write(j->fd, line, total);
    } while (w == -1 && errno == EINTR);
    if (w != (ssize_t)total) {
        return -1;
    }
    if (fsync(j->fd) == -1) {
        return -1;
    }
    return 0;
}

int ljournal_replay(const char *path, ljournal_cb cb, void *arg, int *bad)
{
    char line[LJOURNAL_LINE_MAX + 32];
    int good = 0, skipped = 0;

    if (bad != NULL) {
        *bad = 0;
    }
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return (errno == ENOENT) ? 0 : -1;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        size_t len = strlen(line);
        if (len == 0 || line[len - 1] != '\n') {
            skipped++; /* torn tail or overlong line */
            continue;
        }
        line[--len] = '\0';
        /* Suffix is " *" + 8 hex digits = 10 characters. */
        if (len < 11 || line[len - 10] != ' ' || line[len - 9] != '*') {
            skipped++;
            continue;
        }
        char *end = NULL;
        unsigned long want = strtoul(line + len - 8, &end, 16);
        if (end != line + len) {
            skipped++;
            continue;
        }
        line[len - 10] = '\0';
        if (ljournal_crc32(line, len - 10) != (uint32_t)want) {
            skipped++;
            continue;
        }
        good++;
        if (cb != NULL) {
            cb(line, arg);
        }
    }
    fclose(f);
    if (bad != NULL) {
        *bad = skipped;
    }
    return good;
}
