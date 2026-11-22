#ifndef BESTTEXTEDITOR_CONVERT_H
#define BESTTEXTEDITOR_CONVERT_H

#include <exec/types.h>

/* bteConvertFont() results */
enum {
    BTEC_OK = 0,
    BTEC_READ,    /* the file could not be read */
    BTEC_FONT,    /* not a font stb_truetype can read, or bad settings */
    BTEC_WRITE,   /* FONTS: could not be written, or the name is taken by
                     a font of another kind */
    BTEC_MEMORY,
    BTEC_STOPPED  /* the progress hook said stop */
};

#define BTEC_MAX_SIZES 16

struct BteConvert {
    CONST_STRPTR file; /* TrueType or OpenType file */
    CONST_STRPTR name; /* font name, without ".font" */
    UWORD sizes[BTEC_MAX_SIZES]; /* pixel heights to make */
    UWORD numSizes;
    BOOL everything;   /* also write <size>.unicode with every character */
    /* called when a size starts (done 0) and every 64 characters of its
     * .unicode file; return FALSE to stop */
    BOOL (*progress)(APTR user, struct BteConvert *c, ULONG done,
                     ULONG total);
    APTR user;
    UWORD current;     /* out: index in sizes being made */
    ULONG glyphs;      /* out: characters in each size */
};

LONG bteConvertFont(struct BteConvert *c);

#endif
