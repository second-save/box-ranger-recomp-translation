/* fr2_modules.h - Box Ranger program table and runner (from Fox Ranger II).
 *
 * Box Ranger is 10 DOS programs.  BOX.EXE is a hub: it reads BOX.REF,
 * applies the sound/voice arguments and execl()s the next program for a
 * route letter; every other program (PROLOG.P1, SEL.P2, BOX2.DAT, EPILOG.P3,
 * BOX1..5.SPR) does its job and execl()s "box.exe r r <letter>" back.  The runner reproduces that chain:
 *
 *   - each program is loaded with mz_load() exactly like DOS (PSP, image,
 *     relocations) and started the way its MSC 6 crt0 would start it
 *     (DS = SS = DGROUP, crt0's stack adjustment, BSS cleared, main(argc,
 *     argv, envp)) - the facts are parsed from each program's own startup
 *     code by tools/crt_ident.py;
 *   - C run-time calls go to native shims chosen by name (identified per
 *     program by instruction-level matching, also tools/crt_ident.py);
 *   - BOX.EXE itself is small hub code, reimplemented natively (fr2_run.c
 *     hub(), from its main at 0000:0000).
 */
#ifndef FOX_FR2_MODULES_H
#define FOX_FR2_MODULES_H
#include <stdint.h>
#include <stddef.h>

typedef struct { uint16_t off; const char *name; } Fr2CrtEntry;

typedef struct {
    const char *name;            /* "st1", "pro3", ...                         */
    uint16_t crt_seg;            /* image segment of crt0 / the C run-time      */
    uint16_t dgroup;             /* image segment of DGROUP (crt0 `mov di,`)    */
    uint16_t hdr_ss, hdr_sp;     /* MZ header initial stack                     */
    uint16_t sp_add;             /* crt0 `add sp,` after switching SS to DGROUP */
    uint16_t bss_lo, bss_hi;     /* DGROUP offsets cleared by crt0              */
    uint16_t main_seg, main_off; /* image address of main()                     */
    const Fr2CrtEntry *crt;      /* run-time entry points the game calls        */
} Fr2Module;

extern const Fr2Module g_fr2_modules[];

const Fr2Module *fr2_module_find(const char *name);

/* Run the game starting with `box <args>` (as BR.BAT does: "box a v").
 * Returns the DOS exit code of the last program. */
int fr2_run(int argc, char **argv);

/* Intro skipping: with fr2_skip_intro set, a new game starts at the title
 * menu (route S) instead of the PROLOG.P1 intro; fr2_intro_skip_key()
 * (Esc/Space during the intro) jumps there at once. */
extern int fr2_skip_intro;
extern int fr2_stage_fade;       /* 1 = fade to black when a stage hands off */
int  fr2_intro_skip_key(void);    /* 1 if the key was used to skip */
int  fr2_pause_key(void);         /* P in a stage: toggle pause; 1 if used */

/* Run the chain starting at an arbitrary program (debugging: "st1 a v V"). */
int fr2_run_program(const char *prog, int argc, char **argv);

#endif
