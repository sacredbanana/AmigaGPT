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

struct BteConvert {
    CONST_STRPTR file; /* TrueType or OpenType file */
    CONST_STRPTR name; /* font name, without ".font" */
    UWORD size;        /* pixel height */
    BOOL everything;   /* also write <size>.unicode with every character */
    /* called every 64 characters; return FALSE to stop */
    BOOL (*progress)(APTR user, ULONG done, ULONG total);
    APTR user;
    ULONG glyphs; /* out: characters written */
};

LONG bteConvertFont(struct BteConvert *c);

#endif
