/* stroke font for screens: chars on a 4 x 6 grid, segments as (x0 y0 x1 y1) nibbles, drawn with raster lines.
 * Shared by the euclid and quad LFO screens. sf_text(r, x, y, scale, text, width, rgba): (x, y) top-left, Q10;
 * returns the x after the text. Unknown chars leave a gap.
 * Each file that includes this gets its own copy of the table (1.5 KiB). In the core image, SF_SHARED_DEFINE makes
 * this file's sf_text the one other core files reach with SF_SHARED (firmware only; kennel/kn_text.c defines it, and
 * kennel/kn_exports.c exports it for the settings feature when that is a file). sf_glyph(c, &n) gives a char's n
 * segments (0 if none) to a file built with SF_SHARED or SF_SHARED_DEFINE (the core's T2 page, screens/soon.c, takes
 * the letters' dot targets and its scroller from it); other files don't get it, so their code is unchanged. */
#ifndef STROKE_FONT_H
#define STROKE_FONT_H
typedef struct { char c; uint8_t n; uint8_t seg[8][4]; } sf_glyph_t;
static void sf_line(void *r, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, const uint8_t *c)
{
    op1_pt a = { x0, y0 }, b = { x1, y1 };
    op1_raster_line(r, &a, &b, w, c);
}
#if defined(SF_SHARED) && !defined(OP1_HOST)
int32_t sf_text(void *r, int32_t x, int32_t y, int32_t s, const char *t, int32_t w, const uint8_t *c);
const uint8_t *sf_glyph(char c, int *n);
#else
static const sf_glyph_t sf_font[] = {
    { '0', 4, { {0,0,4,0},{4,0,4,6},{4,6,0,6},{0,6,0,0} } },
    { '1', 2, { {1,1,2,0},{2,0,2,6} } },
    { '2', 5, { {0,0,4,0},{4,0,4,3},{4,3,0,3},{0,3,0,6},{0,6,4,6} } },
    { '3', 4, { {0,0,4,0},{4,0,4,6},{4,6,0,6},{1,3,4,3} } },
    { '4', 3, { {0,0,0,3},{0,3,4,3},{4,0,4,6} } },
    { '5', 5, { {4,0,0,0},{0,0,0,3},{0,3,4,3},{4,3,4,6},{4,6,0,6} } },
    { '6', 5, { {4,0,0,0},{0,0,0,6},{0,6,4,6},{4,6,4,3},{4,3,0,3} } },
    { '7', 2, { {0,0,4,0},{4,0,1,6} } },
    { '8', 5, { {0,0,4,0},{4,0,4,6},{4,6,0,6},{0,6,0,0},{0,3,4,3} } },
    { '9', 5, { {4,3,0,3},{0,3,0,0},{0,0,4,0},{4,0,4,6},{4,6,0,6} } },
    { 'A', 4, { {0,6,0,0},{0,0,4,0},{4,0,4,6},{0,3,4,3} } },
    { 'B', 6, { {0,0,0,6},{0,0,3,0},{3,0,3,3},{0,3,4,3},{4,3,4,6},{4,6,0,6} } },
    { 'C', 3, { {4,0,0,0},{0,0,0,6},{0,6,4,6} } },
    { 'D', 5, { {0,0,0,6},{0,0,3,0},{3,0,4,2},{4,2,4,6},{4,6,0,6} } },
    { 'E', 4, { {4,0,0,0},{0,0,0,6},{0,6,4,6},{0,3,3,3} } },
    { 'F', 3, { {4,0,0,0},{0,0,0,6},{0,3,3,3} } },
    { 'G', 5, { {4,0,0,0},{0,0,0,6},{0,6,4,6},{4,6,4,3},{4,3,2,3} } },
    { '#', 4, { {1,0,1,6},{3,0,3,6},{0,2,4,2},{0,4,4,4} } },
    { '/', 1, { {4,0,0,6} } },
    { 'T', 2, { {0,0,4,0},{2,0,2,6} } },
    { '+', 2, { {0,3,4,3},{2,1,2,5} } },
    { '-', 1, { {0,3,4,3} } },
    { '%', 3, { {4,0,0,6},{0,0,0,1},{4,5,4,6} } },
    { 'P', 4, { {0,6,0,0},{0,0,4,0},{4,0,4,3},{4,3,0,3} } },
    { '.', 1, { {1,5,1,6} } },
    { 'S', 5, { {4,0,0,0},{0,0,0,3},{0,3,4,3},{4,3,4,6},{4,6,0,6} } },
    { 'Y', 3, { {0,0,2,3},{4,0,2,3},{2,3,2,6} } },
    { 'N', 3, { {0,6,0,0},{0,0,4,6},{4,6,4,0} } },
    { 'R', 5, { {0,6,0,0},{0,0,4,0},{4,0,4,3},{4,3,0,3},{1,3,4,6} } },
    { 'H', 3, { {0,0,0,6},{4,0,4,6},{0,3,4,3} } },
    { 'I', 3, { {2,0,2,6},{1,0,3,0},{1,6,3,6} } },
    { 'L', 2, { {0,0,0,6},{0,6,4,6} } },
    { 'M', 4, { {0,6,0,0},{0,0,2,3},{2,3,4,0},{4,0,4,6} } },
    { 'O', 4, { {0,0,4,0},{4,0,4,6},{4,6,0,6},{0,6,0,0} } },
    { 'U', 3, { {0,0,0,6},{0,6,4,6},{4,6,4,0} } },
    { 'V', 2, { {0,0,2,6},{2,6,4,0} } },
    { 'X', 2, { {0,0,4,6},{4,0,0,6} } },
    { 'K', 3, { {0,0,0,6},{4,0,0,3},{0,3,4,6} } },
    { 'Z', 3, { {0,0,4,0},{4,0,0,6},{0,6,4,6} } },
    { ':', 2, { {2,1,2,2},{2,4,2,5} } },
    { 'J', 3, { {4,0,4,6},{4,6,0,6},{0,6,0,4} } },          /* J Q W _ , : the text entry (kennel/kn_text.c) */
    { 'Q', 5, { {0,0,4,0},{4,0,4,6},{4,6,0,6},{0,6,0,0},{2,4,4,6} } },
    { 'W', 4, { {0,0,0,6},{0,6,2,3},{2,3,4,6},{4,6,4,0} } },
    { '_', 1, { {0,6,4,6} } },
    { ',', 1, { {2,5,1,7} } },
};
/* text at (x, y) top-left, scale s px per grid unit (Q10); returns the x after the text */
#ifdef SF_SHARED_DEFINE
int32_t sf_text(void *r, int32_t x, int32_t y, int32_t s, const char *t, int32_t w, const uint8_t *c);
#else
static
#endif
int32_t sf_text(void *r, int32_t x, int32_t y, int32_t s, const char *t, int32_t w, const uint8_t *c)
{
    for (; *t; t++) {
        for (unsigned k = 0; k < sizeof sf_font / sizeof sf_font[0]; k++) if (sf_font[k].c == *t) {
            for (int j = 0; j < sf_font[k].n; j++) {
                const uint8_t *g = sf_font[k].seg[j];
                sf_line(r, x + g[0] * s, y + g[1] * s, x + g[2] * s, y + g[3] * s, w, c);
            }
            break;
        }
        x += (*t == '1' || *t == '.' ? 4 : 6) * s;
    }
    return x;
}
#if defined(SF_SHARED_DEFINE) || defined(SF_SHARED)
#ifdef SF_SHARED_DEFINE
const uint8_t *sf_glyph(char c, int *n);
#else
static __attribute__((unused))
#endif
const uint8_t *sf_glyph(char c, int *n)                 /* the char's segments (x0 y0 x1 y1 each), *n of them; 0 if none */
{
    for (unsigned k = 0; k < sizeof sf_font / sizeof sf_font[0]; k++)
        if (sf_font[k].c == c) { *n = sf_font[k].n; return sf_font[k].seg[0]; }
    *n = 0;
    return 0;
}
#endif
#endif
#endif
