/* fr2_translation.h - English text applied to the pristine programs at load
 * time (see tools/gen_translation_c.py). */
#ifndef FOX_FR2_TRANSLATION_H
#define FOX_FR2_TRANSLATION_H
#include <stdint.h>

typedef struct {
    const char *module;     /* "prolog", "epilog"                            */
    uint32_t lin;           /* image offset of the Korean string as drawn    */
    int center;             /* shift x to keep the (wider) line centred      */
    const char *english;
} Fr2Text;

extern const Fr2Text g_fr2_texts[];

#endif
