/* test_box_import - import an installed Box Ranger folder, then compare each
 * natively unpacked program with the emulator-unpacked copy in work/pristine
 * (tools/unpack_exe.py).  usage: HOME=<scratch> test_box_import <DOS folder> */
#include "fr2_launcher.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)

static unsigned char *slurp(const char *p, long *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *d = malloc((size_t)*n + 1);
    if (d && fread(d, 1, (size_t)*n, f) != (size_t)*n) { free(d); d = NULL; }
    fclose(f);
    return d;
}

/* -1 = same program, -2 = missing, else first differing offset.  The MZ
 * min-alloc word (0Ah) and trailing zero padding are allowed to differ
 * (src/pklite.h: min-alloc is derived from SS:SP, the tail is not kept). */
static long cmp_files(const char *a, const char *b)
{
    long na, nb, r = -1;
    unsigned char *x = slurp(a, &na), *y = slurp(b, &nb);
    if (!x || !y) { free(x); free(y); return -2; }
    if (na > 11 && nb > 11) { x[10] = y[10]; x[11] = y[11]; }
    while (na && !x[na - 1]) na--;
    while (nb && !y[nb - 1]) nb--;
    for (long i = 0; i < (na > nb ? na : nb); i++)
        if (i >= na || i >= nb || x[i] != y[i]) { r = i; break; }
    free(x); free(y);
    return r;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: HOME=<scratch> %s <Box Ranger DOS folder>\n", argv[0]); return 2; }
    LauncherConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    char msg[256];
    CHECK(fr2_import("/nonexistent", &cfg, msg, sizeof msg) == -1);
    int r = fr2_import(argv[1], &cfg, msg, sizeof msg);
    fprintf(stderr, "import: %s\n", msg);
    CHECK(r == 0 && fr2_data_ready(cfg.game_dir));
    static const char *mods[] = { "MENU", "PROLOG", "SEL", "EPILOG", "STG1", "STG2", "STG3", "STG4", "STG5", NULL };
    for (int i = 0; mods[i]; i++) {
        char a[1200], b[256];
        snprintf(a, sizeof a, "%s/unpacked/%s.EXE", cfg.game_dir, mods[i]);
        snprintf(b, sizeof b, "work/pristine/%s.EXE", mods[i]);
        long d = cmp_files(a, b);
        fprintf(stderr, "%-7s %s\n", mods[i], d == -1 ? "identical" : d == -2 ? "missing" : "DIFFERS");
        if (d >= 0) fprintf(stderr, "        first difference at %ld\n", d);
        CHECK(d == -1);
    }
    LauncherConfig c2 = cfg;                       /* re-import from the imported copy itself */
    CHECK(fr2_import(cfg.game_dir, &c2, msg, sizeof msg) == 0 && fr2_data_ready(c2.game_dir));
    fprintf(stderr, fails ? "%d FAILED\n" : "ok\n", fails);
    return fails != 0;
}
