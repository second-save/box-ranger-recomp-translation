/* fr2_run.c - load and run the Box Ranger program chain (see fr2_modules.h). */
#include "fr2_modules.h"
#include "fr2_translation.h"
#include "cheat.h"
#include "cpu.h"
#include "crt_shims.h"
#include "ctvoice.h"
#include "audio.h"
#include "dos.h"
#include "heap.h"
#include "mem.h"
#include "mz_load.h"
#include "platform.h"
#include "recomp_rt.h"
#include "vga_modex.h"
#include <ctype.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "recomp_menu_gen.h"
#include "recomp_prolog_gen.h"
#include "recomp_sel_gen.h"
#include "recomp_epilog_gen.h"
#include "recomp_stg1_gen.h"
#include "recomp_stg2_gen.h"
#include "recomp_stg3_gen.h"
#include "recomp_stg4_gen.h"
#include "recomp_stg5_gen.h"

#define LOAD_SEG 0x0800

static int trace(void);

static const struct { const char *name; void (*reg)(void); } g_regs[] = {
    { "menu", recomp_register_menu },
    { "prolog", recomp_register_prolog },
    { "sel", recomp_register_sel },
    { "epilog", recomp_register_epilog },
    { "stg1", recomp_register_stg1 },
    { "stg2", recomp_register_stg2 },
    { "stg3", recomp_register_stg3 },
    { "stg4", recomp_register_stg4 },
    { "stg5", recomp_register_stg5 },
};

const Fr2Module *fr2_module_find(const char *name)
{
    for (const Fr2Module *m = g_fr2_modules; m->name; m++)
        if (!strcasecmp(m->name, name)) return m;
    return NULL;
}

/* ------------------------------------------------------------ natives */

/* ST1 0891:0008 - builds the sine/cosine tables (x87 code through the MSC
 * emulator interrupts, which the recompiler does not translate):
 *   for (i = 0, d = 0.0; d < 360.0; d += 1.0, i++) {
 *       sin_tab[i] = (long)(sin(d * 3.141592 / 180.0) * 100);   es=[0E96]:3104
 *       cos_tab[i] = (long)(cos(d * 3.141592 / 180.0) * 100);   es=[0E98]:36A6
 *   }
 * The constants are the game's own (DGROUP 0E86 = 3.141592, 0E8E = 180.0). */
typedef struct { uint16_t k1, k2, sin_ptr, sin_off, cos_ptr, cos_off; } TrigLayout;
static void trig_tables(Cpu *c, const TrigLayout *L)
{
    double k1, k2;
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = rd8(c->ds, (uint16_t)(L->k1 + i));
    memcpy(&k1, b, 8);
    for (int i = 0; i < 8; i++) b[i] = rd8(c->ds, (uint16_t)(L->k2 + i));
    memcpy(&k2, b, 8);
    uint16_t s_seg = rd16(c->ds, L->sin_ptr), c_seg = rd16(c->ds, L->cos_ptr);
    int i = 0;
    for (double d = 0.0; d < 360.0; d += 1.0, i++) {
        double a = d * k1 / k2;
        int32_t sv = (int32_t)(sin(a) * 100.0), cv = (int32_t)(cos(a) * 100.0);
        wr16(s_seg, (uint16_t)(L->sin_off + 4 * i), (uint16_t)sv);
        wr16(s_seg, (uint16_t)(L->sin_off + 4 * i + 2), (uint16_t)((uint32_t)sv >> 16));
        wr16(c_seg, (uint16_t)(L->cos_off + 4 * i), (uint16_t)cv);
        wr16(c_seg, (uint16_t)(L->cos_off + 4 * i + 2), (uint16_t)((uint32_t)cv >> 16));
    }
    c->ax = (uint16_t)i;
    c->sp = (uint16_t)(c->sp + 4);                         /* retf */
}

/* Creative's voice drivers are linked into the programs as raw blobs
 * (paragraph aligned, `jmp near` + signature) and called at seg:0000 with the
 * register ABI.  They program the SB DSP/DMA directly, so they are replaced. */
static void register_voice_drivers(uint32_t image_size, int verbose)
{
    uint32_t base = LIN(LOAD_SEG, 0);
    for (uint32_t a = 0; a + 16 < image_size; a += 16) {
        if (ram[base + a] != 0xE9) continue;
        const char *sig = (const char *)&ram[base + a + 3];
        RecompFn fn = NULL; const char *nm = NULL;
        if (!memcmp(sig, "CT-VOICE", 8)) { fn = ctvoice_entry; nm = "ctvoice_entry"; }
        else if (!memcmp(sig, "CTVDSK", 6)) { fn = ctvdsk_entry; nm = "ctvdsk_entry"; }
        if (!fn) continue;
        far_register((uint16_t)(a >> 4), 0x0000, fn, nm);
        if (verbose) fprintf(stderr, "fr2:   %s at %04X:0000\n", nm, a >> 4);
    }
}


/* Frame pacing for ST2, ST22, ST3, ST32, ST4, ST42.
 *
 * Every stage installs the same C timer handler (INT 08h, chained at the
 * BIOS 18.2 Hz cadence) that clears a "frame due" byte in DGROUP.  ST1, ST5,
 * ST6, ST62 and ST63 start each main-loop pass with
 *     while (flag) ;  flag = 1;
 * so the game runs one frame per BIOS tick (~18 fps).  These six stages still
 * clear the flag but their main loop never waits on it: on 1993 hardware
 * the 3D rendering was slow enough to hide that, but recompiled code runs
 * at several hundred frames per second.  The wait is restored here, around
 * the first call of the main loop (filtered on the return address, since the
 * same function may also be called elsewhere). */
typedef struct {
    const char *prog;
    uint16_t seg, off;          /* first function called by the main loop */
    uint32_t ret_lin;           /* image-linear return address in the loop */
    uint16_t flag;              /* DGROUP byte cleared by the timer handler */
    RecompFn fn;                /* the recompiled function */
} FrameSync;
static const FrameSync g_frame_sync[] = { { NULL, 0, 0, 0, 0, NULL } };
static const FrameSync *g_fs;

static void frame_sync_wait(Cpu *c)
{
    uint16_t ret_ip = rd16(c->ss, c->sp), ret_cs = rd16(c->ss, (uint16_t)(c->sp + 2));
    uint32_t ret_lin = ((uint32_t)(uint16_t)(ret_cs - g_load_seg) << 4) + ret_ip;
    if (ret_lin == g_fs->ret_lin && c->ifl) {
        uint64_t t0 = platform_now_us();      /* never hang if no tick ever comes */
        while (rd8(c->ds, g_fs->flag) && platform_now_us() - t0 < 200000) rt_poll_slow(c, 0);
        wr8(c->ds, g_fs->flag, 1);
    }
    g_fs->fn(c);
}

/* Konami code (cheat.c): infinite shield.  Each stage keeps the player's
 * shield in a far data segment reached through a word in DGROUP
 * (`mov es, [ptr]; ... es:[off]`): a word, full = BOX.REF's shield (6 on
 * normal), 4B0h..4B6h while the ship explodes.  Two routines per stage:
 *  - hit: returns at once if the shield is 0 or exploding, else flashes the
 *    ship, subtracts 1 and calls `kill` when it reaches 0 (or exceeds 10)
 *  - kill: starts the explosion (shield = 4B6h); also called directly by
 *    terrain collisions (stg1 058D:2337)
 * With the cheat on, `hit` first adds the 1 it is about to take, so the
 * ship still flashes but keeps its shield, and `kill` does nothing. */
typedef struct {
    const char *prog; uint16_t seg_ptr, off;
    uint16_t hit_seg, hit_off; RecompFn hit;
    uint16_t kill_seg, kill_off; RecompFn kill;
} ShieldVar;
static const ShieldVar g_shield_vars[] = {
    { "stg1", 0x0E08, 0x284E, 0x0A8A, 0x0587, f_stg1_0A8A_0587, 0x0A8A, 0x052D, f_stg1_0A8A_052D },
    { "stg2", 0x0E60, 0x28EA, 0x0B7F, 0x0508, f_stg2_0B7F_0508, 0x0B7F, 0x04AE, f_stg2_0B7F_04AE },
    { "stg3", 0x0E48, 0x287C, 0x0AC1, 0x0504, f_stg3_0AC1_0504, 0x0AC1, 0x04AA, f_stg3_0AC1_04AA },
    { "stg4", 0x0ECC, 0x27F8, 0x0A88, 0x050E, f_stg4_0A88_050E, 0x0A88, 0x04B4, f_stg4_0A88_04B4 },
    { "stg5", 0x0D02, 0x17A2, 0x098A, 0x050A, f_stg5_098A_050A, 0x098A, 0x04B0, f_stg5_098A_04B0 },
    { NULL, 0, 0, 0, 0, NULL, 0, 0, NULL }
};
static const ShieldVar *g_shield;
static uint16_t g_shield_dgroup;

static void shield_hit(Cpu *c)
{
    if (cheat_is_infinite_shield()) {
        uint16_t seg = rd16(SEG(g_shield_dgroup), g_shield->seg_ptr);
        uint16_t v = rd16(seg, g_shield->off);
        if (v >= 1 && v <= 10) wr16(seg, g_shield->off, (uint16_t)(v + 1));
    }
    g_shield->hit(c);
}

static void shield_kill(Cpu *c)
{
    if (!cheat_is_infinite_shield()) { g_shield->kill(c); return; }
    c->sp = (uint16_t)(c->sp + 4);                        /* retf: no explosion */
}

static void register_natives(const char *name, uint32_t image_size)
{
    cheat_fr2 = 1;
    g_shield = NULL;
    for (size_t i = 0; g_shield_vars[i].prog; i++)
        if (!strcmp(name, g_shield_vars[i].prog)) {
            const Fr2Module *m = fr2_module_find(name);
            if (!m) break;
            g_shield = &g_shield_vars[i]; g_shield_dgroup = m->dgroup;
            far_register(g_shield->hit_seg, g_shield->hit_off, shield_hit, "shield_hit");
            far_register(g_shield->kill_seg, g_shield->kill_off, shield_kill, "shield_kill");
        }

    g_fs = NULL;
    for (size_t i = 0; g_frame_sync[i].prog; i++)
        if (!strcmp(name, g_frame_sync[i].prog)) {
            g_fs = &g_frame_sync[i];
            far_register(g_fs->seg, g_fs->off, frame_sync_wait, "frame_sync_wait");
        }
    register_voice_drivers(image_size, trace());
}

/* ------------------------------------------------------------ exec chain */

typedef struct { char path[128]; int argc; char argv[16][64]; } ExecReq;
static ExecReq g_req;
static char g_cur[16];                 /* program being run */
static int g_skip_pending;
int fr2_skip_intro;
static jmp_buf g_exec_jb;
static int g_trace = -1;

static int trace(void)
{
    if (g_trace < 0) g_trace = getenv("FR2_TRACE_EXEC") != NULL;
    return g_trace;
}

static void set_req(const char *path, int argc, char **argv)
{
    memset(&g_req, 0, sizeof g_req);
    snprintf(g_req.path, sizeof g_req.path, "%s", path);
    for (int i = 0; i < argc && i < 16 && argv[i]; i++, g_req.argc++)
        snprintf(g_req.argv[i], sizeof g_req.argv[i], "%s", argv[i]);
}

/* Esc/Space during PRO1-PRO4: the platform calls this from inside the
 * running program; the jump happens at the next poll (see intro_poll). */
int fr2_intro_skip_key(void)
{
    if (strcmp(g_cur, "prolog")) return 0;
    g_skip_pending = 1;
    return 1;
}

/* P pauses only inside a stage, so it still types in the high-score name entry */
int fr2_pause_key(void)
{
    if (strncmp(g_cur, "stg", 3)) return 0;
    platform_toggle_pause();
    return 1;
}

static void exec_hook(const char *path, int argc, char **argv);
/* polled from the platform loop: leave the intro the way PRO4 does,
 * through the hub with route N (title screen); "L" reloads FR.REF */
static void (*g_prev_poll)(Cpu *c, uint32_t at);
static void intro_poll(Cpu *c, uint32_t at)
{
    if (g_prev_poll) g_prev_poll(c, at);
    if (g_skip_pending) {
        g_skip_pending = 0;
        char *av[] = { "box.exe", "r", "r", "S", NULL };   /* as PROLOG ends */
        exec_hook("box.exe", 4, av);
    }
}

int fr2_stage_fade = 1;

static void exec_hook(const char *path, int argc, char **argv)
{
    /* A cleared stage execs the next program straight away (ST4 1625: no fade);
     * on 1993 hardware the disk load hid that, here it is a hard cut. */
    if (fr2_stage_fade && !strncmp(g_cur, "stg", 3)) platform_fade_out(1000);
    set_req(path, argc, argv);
    longjmp(g_exec_jb, 1);
}

/* "C:\BOX\PROLOG.P1" -> "prolog".  Box Ranger hides its programs behind
 * data extensions: BOX2.DAT is the menu, BOX1..5.SPR are the stages. */
static void prog_name(const char *path, char *out, size_t n)
{
    const char *b = path;
    for (const char *p = path; *p; p++) if (*p == '\\' || *p == '/' || *p == ':') b = p + 1;
    char f[32]; size_t k = 0;
    for (; b[k] && k + 1 < sizeof f; k++) f[k] = (char)tolower((unsigned char)b[k]);
    f[k] = 0;
    if (!strcmp(f, "box2.dat")) { snprintf(out, n, "menu"); return; }
    if (!strncmp(f, "box", 3) && f[3] >= '1' && f[3] <= '5' && !strcmp(f + 4, ".spr")) { snprintf(out, n, "stg%c", f[3]); return; }
    char *dot = strchr(f, '.'); if (dot) *dot = 0;
    snprintf(out, n, "%s", f);
}

static int find_exe(const char *name, char *out, size_t n)
{
    char up[32]; size_t k = 0;
    for (; name[k] && k + 1 < sizeof up; k++) up[k] = (char)toupper((unsigned char)name[k]);
    up[k] = 0;
    /* unpacked programs: <game>/unpacked/ (made by the launcher's import, see
     * pklite.h), else the dev copies from tools/unpack_exe.py */
    for (int i = 0; i < 2; i++) {
        if (i == 0) snprintf(out, n, "%s/unpacked/%s.EXE", dos_game_dir(), up);
        else snprintf(out, n, "work/pristine/%s.EXE", up);
        FILE *f = fopen(out, "rb");
        if (f) { fclose(f); return 0; }
    }
    return -1;
}

/* ------------------------------------------------------------ translation */

/* The cutscenes draw every line through one routine taking a far string
 * pointer.  A native wrapper looks the pointer up (as an image offset) in the
 * translation table and passes the English copy instead; the program image
 * and the recompiled code are left untouched.  BOX_TRACE_TEXT=1 logs every
 * string drawn (to collect the table's addresses). */
typedef struct {
    const char *prog;
    uint16_t seg, off;          /* text routine                                */
    uint8_t arg;                /* byte offset of the far pointer among its args */
    RecompFn fn;
} TextHook;
static const TextHook g_text_hooks[] = {
    { "prolog", 0x05A3, 0x06BC, 6, f_prolog_05A3_06BC },   /* (x, y, colour, s, flag) */
    { "epilog", 0x06A8, 0x05DB, 6, f_epilog_06A8_05DB },   /* (x, y, colour, s)       */
    { NULL, 0, 0, 0, NULL }
};
static const TextHook *g_th;
static const Fr2Text *g_tr_first;
static uint16_t g_tr_seg, g_tr_off[512];
static int g_tr_n, g_trace_text = -1;

static void text_hook(Cpu *c)
{
    uint16_t a = (uint16_t)(c->sp + 4 + g_th->arg);
    uint16_t off = rd16(c->ss, a), seg = rd16(c->ss, (uint16_t)(a + 2));
    uint32_t lin = ((uint32_t)(uint16_t)(seg - g_load_seg) << 4) + off;
    int hit = -1;
    for (int i = 0; i < g_tr_n; i++) if (g_tr_first[i].lin == lin) { hit = i; break; }
    if (g_trace_text < 0) g_trace_text = getenv("BOX_TRACE_TEXT") != NULL;
    if (g_trace_text) {
        char s[64]; int k = 0;
        for (; k < 63 && rd8(seg, (uint16_t)(off + k)); k++) s[k] = (char)rd8(seg, (uint16_t)(off + k));
        s[k] = 0;
        fprintf(stderr, "text %s %05X %s |%s|\n", g_cur, lin, hit >= 0 ? "EN" : "--", s);
    }
    if (hit >= 0) {
        if (g_tr_first[hit].center) {                       /* x is the first argument; 8 px per byte */
            int kl = 0;
            while (kl < 255 && rd8(seg, (uint16_t)(off + kl))) kl++;
            int16_t x = (int16_t)rd16(c->ss, (uint16_t)(c->sp + 4));
            wr16(c->ss, (uint16_t)(c->sp + 4), (uint16_t)(x + (kl - (int)strlen(g_tr_first[hit].english)) * 4));
        }
        wr16(c->ss, a, g_tr_off[hit]); wr16(c->ss, (uint16_t)(a + 2), g_tr_seg);
    }
    g_th->fn(c);
}

static void apply_translation(const char *name)
{
    g_th = NULL; g_tr_n = 0;
    for (const TextHook *h = g_text_hooks; h->prog; h++) if (!strcmp(h->prog, name)) g_th = h;
    size_t need = 0;
    for (const Fr2Text *t = g_fr2_texts; t->module; t++)
        if (!strcmp(t->module, name)) { if (!g_tr_n++) g_tr_first = t; need += strlen(t->english) + 1; }
    if (!g_th) return;
    far_register(g_th->seg, g_th->off, text_hook, "text_hook");
    if (!g_tr_n) return;
    if (g_tr_n > (int)(sizeof g_tr_off / sizeof *g_tr_off)) g_tr_n = sizeof g_tr_off / sizeof *g_tr_off;
    g_tr_seg = heap_alloc_paras((uint32_t)need);
    if (!g_tr_seg) { fprintf(stderr, "box: %s: no memory for the translation\n", name); g_tr_n = 0; return; }
    uint16_t o = 0;
    for (int i = 0; i < g_tr_n; i++) {
        g_tr_off[i] = o;
        for (const char *p = g_tr_first[i].english; ; p++) { wr8(g_tr_seg, o++, (uint8_t)*p); if (!*p) break; }
    }
}

/* Stage names: SEL.P2 shows "STAGE n" on a balloon with the stage's name,
 * Korean pixel art, sprites 2-6 of SEL.PAT (15 px high, colour 255 on 0).
 * They are redrawn in English with the game's own 8x16 ASCII font (BOX.DAT
 * +760, rows 1-15 hold all the ink), packed proportionally, and stored raw
 * (directory size 0, as SEL.PAT's sprites 9-10 already are).  The rebuilt
 * file is served from memory (crt_overlay_set); the game files are not
 * touched and nothing derived from them is shipped. */
static const char *const g_stage_names[5] = {
    "Seek the Hermit",     /* 백두선인을 찾아서 - in search of the Hermit of Baekdu */
    "Han River Battle",    /* 한강대첩 - the great battle of the Han river           */
    "Mangu-ri",            /* 망우리 - Seoul's Mangu-ri cemetery (the graveyard stage) */
    "Heavenly Realm",      /* 천상계 - the realm of the immortals                    */
    "Final Showdown",      /* 마지막대결 - the final duel                             */
};

static uint8_t *read_game_file(const char *name, long *n)
{
    char host[1024];
    if (dos_resolve(name, host, sizeof host, 1)) return NULL;
    FILE *f = fopen(host, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = *n > 0 ? malloc((size_t)*n) : NULL;
    if (d && fread(d, 1, (size_t)*n, f) != (size_t)*n) { free(d); d = NULL; }
    fclose(f);
    return d;
}

/* columns of `s` in the 8x16 font: one byte per column, bit r = row r+1 */
static int name_columns(const uint8_t *font, const char *s, uint16_t *col, int max)
{
    int n = 0;
    for (; *s; s++) {
        if (*s == ' ') { for (int k = 0; k < 3 && n < max; k++) col[n++] = 0; continue; }
        const uint8_t *g = font + (size_t)(*s - 32) * 16;
        int lo = 8, hi = -1;
        uint16_t c[8] = { 0 };
        for (int x = 0; x < 8; x++) {
            for (int r = 1; r < 16; r++) if (g[r] & (0x80 >> x)) c[x] |= (uint16_t)(1u << (r - 1));
            if (c[x]) { if (x < lo) lo = x; hi = x; }
        }
        for (int x = lo; x <= hi && n < max; x++) col[n++] = c[x];
        if (n < max) col[n++] = 0;                                    /* letter spacing */
    }
    return n > 0 ? n - 1 : 0;
}

static void build_stage_names(void)
{
    enum { N = 15, H = 15 };
    long pn, fn;
    uint8_t *pat = read_game_file("sel.pat", &pn), *dat = read_game_file("box.dat", &fn);
    uint8_t *out = NULL;
    long sz[N], w[N], h[N], off[N], o = 0;
    if (!pat || !dat || pn < N * 6 || fn < 760 + 1520) goto done;
    for (int i = 0; i < N; i++) {                                     /* directory: N x (w, h, packed) at EOF */
        const uint8_t *e = pat + pn - N * 6 + i * 6;
        w[i] = e[0] | e[1] << 8; h[i] = e[2] | e[3] << 8; sz[i] = e[4] | e[5] << 8;
        if (!sz[i]) sz[i] = w[i] * h[i];
        off[i] = o; o += sz[i];
    }
    if (o != pn - N * 6) goto done;                                   /* not the SEL.PAT we know */
    for (int i = 2; i <= 6; i++) if (h[i] < 13 || h[i] > 16) goto done;      /* 14-15 px name strips */
    out = malloc((size_t)pn + 5 * 320 * H);
    if (!out) goto done;
    long q = 0;
    uint8_t dir[N * 6];
    for (int i = 0; i < N; i++) {
        long ww = w[i], ss = sz[i];
        if (i >= 2 && i <= 6) {
            uint16_t col[320];
            ww = name_columns(dat + 760, g_stage_names[i - 2], col, 320);
            ss = 0;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < ww; x++) out[q++] = (col[x] >> y & 1) ? 0xFF : 0x00;
        } else {
            memcpy(out + q, pat + off[i], (size_t)sz[i]); q += sz[i];
            ss = pat[pn - N * 6 + i * 6 + 4] | pat[pn - N * 6 + i * 6 + 5] << 8;
        }
        long hh = (i >= 2 && i <= 6) ? H : h[i];
        uint8_t *e = dir + i * 6;
        e[0] = (uint8_t)ww; e[1] = (uint8_t)(ww >> 8); e[2] = (uint8_t)hh; e[3] = (uint8_t)(hh >> 8);
        e[4] = (uint8_t)ss; e[5] = (uint8_t)(ss >> 8);
    }
    memcpy(out + q, dir, sizeof dir); q += sizeof dir;
    crt_overlay_set("sel.pat", out, (size_t)q);
done:
    if (!out) fprintf(stderr, "box: SEL.PAT not recognised, stage names stay in Korean\n");
    free(out); free(pat); free(dat);
}

/* ------------------------------------------------------------ BOX.EXE hub */

#define BOX_REF_SIZE 0x18
static int box_ref_io(uint8_t *st, int save)
{
    char host[1024];
    if (dos_resolve("box.ref", host, sizeof host, !save)) return -1;
    FILE *f = fopen(host, save ? "wb" : "rb");
    if (!f) return -1;
    size_t r = save ? fwrite(st, 1, BOX_REF_SIZE, f) : fread(st, 1, BOX_REF_SIZE, f);
    fclose(f);
    return r == BOX_REF_SIZE ? 0 : -1;
}

/* BOX.EXE main (img 0000:0000).  `box <I|A|M|S|R> <v|m> [ROUTE]`; BOX.REF is
 * read into DGROUP 02E7:0004 (st[k] = es:[4+k]).  Returns 1 with g_req set
 * to the next program, 0 when BOX itself exits. */
static int hub(void)
{
    int argc = g_req.argc;
    const char *argv[17] = { 0 };
    for (int i = 0; i < argc; i++) argv[i] = g_req.argv[i];

    uint8_t st[BOX_REF_SIZE] = { 0 };
    box_ref_io(st, 0);                                      /* 0390 */
    if (argc < 2) { fputs("Usage : BOX <I | A | M | S>\n", stdout); return 0; }
    char v = argv[2] ? argv[2][0] : 0;                      /* argv[2]==NULL reads DS:0 = 0 */
    st[1] = (uint8_t)(v == 'v' ? 2 : v == 'm' ? 1 : 0);
    switch (toupper((unsigned char)argv[1][0])) {
    case 'I': st[0] = 1; break;
    case 'A': st[0] = 2; break;
    case 'M': st[0] = 3; break;
    case 'S': st[0] = 4; break;
    case 'R': box_ref_io(st, 0); break;
    default: fputs("Usage : BOX <I | A | M | S>\n", stdout); return 0;
    }
    char route;
    if (argc < 4) {
        vga_fox_set_mode_y(&g_vga);                         /* 032E: mode 13h unchained, CRTC byte mode */
        route = fr2_skip_intro ? 'S' : 'P';                 /* S = title / menu (sel.p2 a) */
        if (route == 'S' && st[0] == 4) {                   /* the intro sends the Sound Canvas set-up */
            long n;
            uint8_t *syx = read_game_file("box1.syx", &n);
            for (long k = 0; syx && k < n; k++) audio_midi_write(syx[k]);
            free(syx);
        }
        st[9] = 3; st[10] = 6;
        box_ref_io(st, 1);                                  /* 03F2 */
    } else {
        route = argv[3][0];
    }
    /* W = BOX2.DAT, the manual look-up protection ("page 2, bar 3, note 8"
     * on a staff); it only reads BOX.REF and execs "box r r N" when passed,
     * so it is skipped. */
    if (route == 'W') route = 'N';
    /* route table at 02FC (execl argument lists) */
    char stage[16];
    const char *l[6] = { 0 };
    switch (route) {
    case 'P': l[0] = "prolog.p1"; l[1] = "k"; l[2] = "P"; break;
    case 'T': l[0] = "prolog.p1"; l[1] = "k"; l[2] = "T"; break;
    case 'S': l[0] = "sel.p2"; l[1] = "k"; l[2] = "a"; break;
    case 'B': l[0] = "sel.p2"; l[1] = "k"; l[2] = "b"; break;
    case 'N': l[0] = "sel.p2"; l[1] = "k"; l[2] = "c"; break;
    case 'W': l[0] = "box2.dat"; l[1] = "k"; l[2] = "s"; l[3] = "s"; break;
    case 'E': l[0] = "epilog.p3"; l[1] = "k"; break;
    case 'K': snprintf(stage, sizeof stage, "box%d.spr", st[3]); l[0] = stage; l[1] = "k"; break;
    default: return 0;
    }
    int n = 0;
    while (l[n]) n++;
    set_req(l[0], n, (char **)l);
    return 1;
}

/* ------------------------------------------------------------ program start */

static int run_program(const char *name)
{
    const Fr2Module *m = fr2_module_find(name);
    void (*reg)(void) = NULL;
    for (size_t i = 0; i < sizeof g_regs / sizeof *g_regs; i++) if (!strcmp(g_regs[i].name, name)) reg = g_regs[i].reg;
    char path[256];
    if (!m || !reg || find_exe(name, path, sizeof path)) {
        fprintf(stderr, "fr2: no program '%s'\n", name);
        return 1;
    }

    char tail[128] = { 0 };
    size_t tl = 0;
    for (int i = 1; i < g_req.argc; i++) {
        size_t a = strlen(g_req.argv[i]);
        if (tl + 1 + a >= sizeof tail) break;
        tail[tl++] = ' '; memcpy(tail + tl, g_req.argv[i], a); tl += a;
    }

    /* fresh conventional memory like a new DOS process (IVT/BIOS area kept) */
    memset(&ram[LIN(LOAD_SEG - 0x10, 0)], 0, VGA_WIN_BASE - LIN(LOAD_SEG - 0x10, 0));
    MzInfo info;
    if (mz_load(path, LOAD_SEG, tail, &info)) return 1;
    heap_init(info.end_seg, (uint16_t)(VGA_WIN_BASE >> 4));

    snprintf(g_cur, sizeof g_cur, "%s", name);
    for (int ch = 0; ch < 9; ch++) audio_opl_write((uint16_t)(0xB0 + ch), 0);   /* key off (no hanging notes) */
    far_reset();
    platform_install();
    if (rt_poll_fn != intro_poll) { g_prev_poll = rt_poll_fn; rt_poll_fn = intro_poll; }
    rt_isr_reset();
    rt_shadow_reset();
    crt_rand_reset();
    ctvoice_reset();
    register_natives(name, info.image_size);
    apply_translation(name);                                   /* before reg(): first registration wins */
    reg();
    for (const Fr2CrtEntry *e = m->crt; e->name; e++) {
        RecompFn fn = crt_shim_lookup(e->name);
        if (!fn) { fprintf(stderr, "fr2: %s: no shim for %s\n", name, e->name); return 1; }
        far_register(m->crt_seg, e->off, fn, e->name);
    }
    crt_init();

    RecompFn main_fn = far_lookup(SEG(m->main_seg), m->main_off);
    if (!main_fn) { fprintf(stderr, "fr2: %s: main %04X:%04X not recompiled\n", name, m->main_seg, m->main_off); return 1; }

    /* crt0: SS = DS = DGROUP, SP += sp_add, BSS cleared */
    Cpu c = { 0 };
    c.ds = c.es = c.ss = SEG(m->dgroup);
    c.sp = (uint16_t)((m->hdr_sp + m->sp_add) & 0xFFFE);
    c.ifl = 1;
    for (uint32_t o = m->bss_lo; o < m->bss_hi; o++) wr8(c.ds, (uint16_t)o, 0);

    /* argv / envp in a heap block: far pointer array, then the strings */
    uint16_t as = heap_alloc_paras(1024);
    uint16_t so = 0x100;
    for (int i = 0; i <= g_req.argc; i++) {
        if (i == g_req.argc) { wr16(as, (uint16_t)(4 * i), 0); wr16(as, (uint16_t)(4 * i + 2), 0); break; }
        const char *a = i ? g_req.argv[i] : path;
        if (!i) { static char a0[64]; snprintf(a0, sizeof a0, "C:\\BOX\\%s.EXE", name);
                  for (char *p = a0; *p; p++) *p = (char)toupper((unsigned char)*p); a = a0; }
        wr16(as, (uint16_t)(4 * i), so); wr16(as, (uint16_t)(4 * i + 2), as);
        for (const char *p = a; *p; p++) wr8(as, so++, (uint8_t)*p);
        wr8(as, so++, 0);
    }
    uint16_t envp_off = 0x80;                                  /* empty environment */
    wr16(as, envp_off, 0); wr16(as, (uint16_t)(envp_off + 2), 0);

    if (trace()) fprintf(stderr, "fr2: run %s%s (main %04X:%04X, DGROUP %04X)\n", name, tail, m->main_seg, m->main_off, m->dgroup);

    push16(&c, as); push16(&c, envp_off);                     /* envp */
    push16(&c, as); push16(&c, 0);                             /* argv */
    push16(&c, (uint16_t)g_req.argc);                          /* argc */
    push16(&c, SEG(m->crt_seg)); push16(&c, 0x0000);           /* return into crt0 */
    c.cs = SEG(m->main_seg);
    main_fn(&c);
    return (int16_t)c.ax;                                      /* crt0: exit(main()) */
}

int fr2_run_program(const char *prog, int argc, char **argv)
{
    crt_exec_hook = exec_hook;
    char *av[17]; av[0] = (char *)prog;
    for (int i = 1; i < argc && i < 16; i++) av[i] = argv[i];
    set_req(prog, argc < 1 ? 1 : argc, av);
    vga_fox_set_mode_y(&g_vga);    /* BOX.EXE sets it once per session; direct --run starts need it too */
    build_stage_names();

    setjmp(g_exec_jb);                                         /* every execl lands here */
    for (;;) {
        char name[32];
        prog_name(g_req.path, name, sizeof name);
        if (trace()) {
            fprintf(stderr, "fr2: exec %s", g_req.path);
            for (int i = 1; i < g_req.argc; i++) fprintf(stderr, " %s", g_req.argv[i]);
            fputc('\n', stderr);
        }
        if (!strcmp(name, "box")) {
            if (!hub()) return 0;
            continue;
        }
        return run_program(name);
    }
}

int fr2_run(int argc, char **argv)
{
    return fr2_run_program("box.exe", argc, argv);
}
