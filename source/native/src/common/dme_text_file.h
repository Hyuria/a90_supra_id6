#ifndef ID6_DME_TEXT_FILE_H
#define ID6_DME_TEXT_FILE_H

/* An optional private table of DME fault texts, installed beside the plugin and never committed
   (T-015: the texts are translated from BMW's dme8ff_r.prg and stay off the public repo).

   Format: one code per line, six hex digits, a tab, the short English text, then a newline.
   Blank lines and lines that do not start with a code and a tab are skipped. A text ends at the
   next tab or newline. At most DME_TEXT_FILE_MAX bytes are read; the built-in summaries remain the
   fallback for codes the file lacks, and for a missing or unreadable file. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DME_TEXT_FILE_MAX = 1024 * 1024 };

struct dme_text_entry { unsigned code; const char *text; };

struct dme_text_file {
    char *buffer;
    struct dme_text_entry *entries;
    unsigned count;
};

static int dme_text_entry_cmp(const void *a, const void *b) {
    const unsigned x = ((const struct dme_text_entry *)a)->code;
    const unsigned y = ((const struct dme_text_entry *)b)->code;
    return x < y ? -1 : x > y;
}

static int dme_text_hex(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 :
           c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static void dme_text_file_free(struct dme_text_file *f) {
    free(f->buffer);
    free(f->entries);
    f->buffer = 0;
    f->entries = 0;
    f->count = 0;
}

/* Returns the number of codes loaded; 0 leaves *f empty. */
static unsigned dme_text_file_load(struct dme_text_file *f, const char *path) {
    FILE *in;
    size_t size, lines = 0, i;
    char *p, *end;
    dme_text_file_free(f);
    if (!path || !(in = fopen(path, "rb"))) return 0;
    f->buffer = (char *)malloc(DME_TEXT_FILE_MAX + 1);
    size = f->buffer ? fread(f->buffer, 1, DME_TEXT_FILE_MAX, in) : 0;
    fclose(in);
    if (!size) { dme_text_file_free(f); return 0; }
    f->buffer[size] = 0;
    for (i = 0; i < size; ++i) lines += f->buffer[i] == '\n';
    f->entries = (struct dme_text_entry *)malloc((lines + 1) * sizeof *f->entries);
    if (!f->entries) { dme_text_file_free(f); return 0; }
    for (p = f->buffer, end = f->buffer + size; p < end;) {
        char *line_end = (char *)memchr(p, '\n', (size_t)(end - p)), *text, *stop;
        unsigned code = 0;
        int ok = 1, k;
        if (!line_end) line_end = end;
        for (k = 0; k < 6 && ok; ++k) {
            const int v = p + k < line_end ? dme_text_hex(p[k]) : -1;
            ok = v >= 0;
            code = code << 4 | (unsigned)(ok ? v : 0);
        }
        if (ok && p + 6 < line_end && p[6] == '\t') {
            text = p + 7;
            stop = text;
            while (stop < line_end && *stop != '\t' && *stop != '\r') ++stop;
            *stop = 0;
            if (*text) {
                f->entries[f->count].code = code;
                f->entries[f->count].text = text;
                ++f->count;
            }
        }
        p = line_end + 1;
    }
    if (!f->count) { dme_text_file_free(f); return 0; }
    qsort(f->entries, f->count, sizeof *f->entries, dme_text_entry_cmp);
    return f->count;
}

static const char *dme_text_file_find(const struct dme_text_file *f, unsigned code) {
    struct dme_text_entry key, *hit;
    if (!f->count) return 0;
    key.code = code;
    key.text = 0;
    hit = (struct dme_text_entry *)bsearch(&key, f->entries, f->count, sizeof *f->entries,
                                           dme_text_entry_cmp);
    return hit ? hit->text : 0;
}

/* Splits text into rows of at most width bytes, breaking at spaces where it can, and calls
   row(ctx, start, length) for each. A word longer than width is cut. Returns the row count, at
   most max_rows; text left over is dropped from the last row. */
static unsigned dme_text_wrap(const char *text, unsigned width, unsigned max_rows,
                              void (*row)(void *, const char *, unsigned), void *ctx) {
    unsigned rows = 0;
    while (*text == ' ') ++text;
    while (*text && rows < max_rows && width) {
        unsigned n = (unsigned)strlen(text), take = n;
        if (n > width) {
            take = width;
            while (take > 0 && text[take] != ' ') --take;
            if (!take) take = width;
        }
        while (take > 0 && text[take - 1] == ' ') --take;
        row(ctx, text, take);
        ++rows;
        text += take;
        while (*text == ' ') ++text;
    }
    return rows;
}

#endif
