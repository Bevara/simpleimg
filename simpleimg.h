/*
 *  Decoders for fourteen simple bitmap formats: PCX, TGA, SGI/RGB, PNM
 *  (PBM/PGM/PPM, and PAM), XBM, XPM, XWD, Sun Raster, WBMP, Radiance HDR,
 *  FITS, DPX and ICO (with CUR).
 *
 *  These are the only formats in this tree with no third-party decoder behind
 *  them, but for the PNG pictures inside an ICO file (stb_image). Each is a header plus either raw samples or a byte-oriented run-length
 *  scheme, so pulling in a library for them would cost more than it saves; the
 *  implementations live in simpleimg.c and are kept free of any GPAC or
 *  emscripten dependency so they can be compiled and tested natively.
 *
 *  Every decoder produces the same thing: a tightly packed 24-bit RGB buffer,
 *  top row first. Greyscale and bilevel sources are replicated across the three
 *  channels and alpha is dropped (an icon is laid on white instead), because neither a GREYSCALE nor an RGBA pid
 *  has an adaptation path to writegen in this build.
 */

#ifndef _SIMPLEIMG_H_
#define _SIMPLEIMG_H_

#include <stddef.h>

typedef enum
{
	SIMPLEIMG_PCX = 0,
	SIMPLEIMG_TGA,
	SIMPLEIMG_SGI,
	SIMPLEIMG_PNM,
	SIMPLEIMG_XBM,
	SIMPLEIMG_XPM,
	SIMPLEIMG_XWD,
	SIMPLEIMG_SUN,
	SIMPLEIMG_WBMP,
	SIMPLEIMG_HDR,
	SIMPLEIMG_FITS,
	SIMPLEIMG_DPX,
	SIMPLEIMG_ICO
} SimpleImgFormat;

/* On success returns 0, stores a malloc()'d RGB buffer in *out (released with
 * simpleimg_free) and the image size in *width and *height. */
int simpleimg_decode(SimpleImgFormat format, const unsigned char *data, size_t size,
                     unsigned char **out, unsigned int *width, unsigned int *height);

void simpleimg_free(unsigned char *buffer);

/* Maps a file extension (without the dot, any case) to a format. Returns 1 and
 * fills *format on success, 0 if the extension is not one of ours. */
int simpleimg_format_from_ext(const char *ext, SimpleImgFormat *format);

#define SIMPLEIMG_OK              0
#define SIMPLEIMG_ERR_MEMORY     -1
#define SIMPLEIMG_ERR_BITSTREAM  -2   /* truncated, or not the format claimed */
#define SIMPLEIMG_ERR_VARIANT    -3   /* a variant of the format not handled here */
#define SIMPLEIMG_ERR_COLOUR     -4   /* XPM: a colour name not in the X11 table */

#endif
