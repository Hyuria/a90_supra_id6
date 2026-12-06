/* The private DME text table loader and the description row wrapper (dme_text_file.h). Host only. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include "dme_text_file.h"

static int failures;
#define CHECK(e) do { if (!(e)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #e); } } while (0)

struct rows { char text[8][64]; unsigned n; };
static void collect(void *ctx, const char *text, unsigned length) {
    struct rows *r = ctx;
    snprintf(r->text[r->n++], sizeof r->text[0], "%.*s", (int)length, text);
}

int main(void) {
    const char *path = "build/test-dme-texts.tsv";
    struct dme_text_file f = {0, 0, 0};
    struct rows r;
    FILE *out = fopen(path, "wb");
    if (!out) return 1;
    fputs("code\tenglish_short\n", out);                 /* a header line is skipped */
    fputs("1A2014\tE-fan off: voltage below safe supply threshold\textra column\n", out);
    fputs("02ff12\tlower-case hex\r\n", out);
    fputs("\n12345\tfive digits\nZZZZZZ\tnot hex\n100213\t\n", out);
    fputs("100215\tThrottle valve, control: open circuit", out);  /* no final newline */
    fclose(out);

    CHECK(dme_text_file_load(&f, path) == 3);
    CHECK(!strcmp(dme_text_file_find(&f, 0x1A2014), "E-fan off: voltage below safe supply threshold"));
    CHECK(!strcmp(dme_text_file_find(&f, 0x02FF12), "lower-case hex"));
    CHECK(!strcmp(dme_text_file_find(&f, 0x100215), "Throttle valve, control: open circuit"));
    CHECK(dme_text_file_find(&f, 0x100213) == 0);        /* empty text: fall back */
    CHECK(dme_text_file_find(&f, 0x012345) == 0);
    dme_text_file_free(&f);
    CHECK(dme_text_file_load(&f, "build/no-such-file.tsv") == 0);
    CHECK(dme_text_file_find(&f, 0x1A2014) == 0);

    memset(&r, 0, sizeof r);
    CHECK(dme_text_wrap("E-fan off: voltage below safe supply threshold", 31, 3, collect, &r) == 2);
    CHECK(!strcmp(r.text[0], "E-fan off: voltage below safe"));
    CHECK(!strcmp(r.text[1], "supply threshold"));
    memset(&r, 0, sizeof r);
    CHECK(dme_text_wrap("Description unavailable", 31, 3, collect, &r) == 1);
    CHECK(!strcmp(r.text[0], "Description unavailable"));
    memset(&r, 0, sizeof r);
    CHECK(dme_text_wrap("Status_Getriebestrang_Abtrieb_Drehzahl_LIN missing", 10, 3, collect, &r) == 3);
    CHECK(!strcmp(r.text[0], "Status_Get") && !strcmp(r.text[1], "riebestran") && !strcmp(r.text[2], "g_Abtrieb_"));
    memset(&r, 0, sizeof r);
    CHECK(dme_text_wrap("   ", 31, 3, collect, &r) == 0);

    printf("test-dme-text-file: %d failures\n", failures);
    return failures != 0;
}
