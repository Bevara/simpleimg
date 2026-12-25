/*
 *  Decoders for PCX, TGA, SGI/RGB, PNM/PAM, XBM, XPM, XWD, Sun Raster, WBMP,
 *  Radiance HDR, FITS and DPX - see simpleimg.h.
 *
 *  Deliberately dependency-free: the C library only (<math.h> for Radiance
 *  HDR, FITS and DPX), so the same sources can be compiled natively and checked against an
 *  independent reader before being built as a side module.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "simpleimg.h"

void simpleimg_free(unsigned char *buffer)
{
	free(buffer);
}

static int ascii_tolower(int c)
{
	return (c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c;
}

static int ext_is(const char *ext, const char *name)
{
	size_t i;
	for (i = 0; name[i]; i++)
	{
		if (!ext[i] || ascii_tolower((unsigned char)ext[i]) != name[i])
			return 0;
	}
	return ext[i] == 0;
}

int simpleimg_format_from_ext(const char *ext, SimpleImgFormat *format)
{
	if (!ext || !format)
		return 0;
	if (ext_is(ext, "pcx"))
	{
		*format = SIMPLEIMG_PCX;
		return 1;
	}
	if (ext_is(ext, "tga") || ext_is(ext, "targa") || ext_is(ext, "icb") ||
	    ext_is(ext, "vda") || ext_is(ext, "vst"))
	{
		*format = SIMPLEIMG_TGA;
		return 1;
	}
	if (ext_is(ext, "sgi") || ext_is(ext, "rgb") || ext_is(ext, "rgba") ||
	    ext_is(ext, "bw") || ext_is(ext, "int") || ext_is(ext, "inta"))
	{
		*format = SIMPLEIMG_SGI;
		return 1;
	}
	if (ext_is(ext, "pnm") || ext_is(ext, "ppm") || ext_is(ext, "pgm") || ext_is(ext, "pbm") ||
	    ext_is(ext, "pam"))
	{
		*format = SIMPLEIMG_PNM;
		return 1;
	}
	if (ext_is(ext, "xbm"))
	{
		*format = SIMPLEIMG_XBM;
		return 1;
	}
	if (ext_is(ext, "xpm"))
	{
		*format = SIMPLEIMG_XPM;
		return 1;
	}
	if (ext_is(ext, "xwd"))
	{
		*format = SIMPLEIMG_XWD;
		return 1;
	}
	if (ext_is(ext, "ras") || ext_is(ext, "sun") || ext_is(ext, "rs") || ext_is(ext, "im1") ||
	    ext_is(ext, "im8") || ext_is(ext, "im24") || ext_is(ext, "im32"))
	{
		*format = SIMPLEIMG_SUN;
		return 1;
	}
	if (ext_is(ext, "wbmp"))
	{
		*format = SIMPLEIMG_WBMP;
		return 1;
	}
	if (ext_is(ext, "hdr") || ext_is(ext, "rgbe"))
	{
		*format = SIMPLEIMG_HDR;
		return 1;
	}
	if (ext_is(ext, "fits") || ext_is(ext, "fit") || ext_is(ext, "fts"))
	{
		*format = SIMPLEIMG_FITS;
		return 1;
	}
	if (ext_is(ext, "dpx"))
	{
		*format = SIMPLEIMG_DPX;
		return 1;
	}
	if (ext_is(ext, "ico") || ext_is(ext, "cur"))
	{
		*format = SIMPLEIMG_ICO;
		return 1;
	}
	return 0;
}

/* Guards every buffer write: dimensions come straight from the file header, so
 * a corrupt or hostile one must not be able to size an allocation past what the
 * pixel loops then fill. */
static int alloc_rgb(unsigned int w, unsigned int h, unsigned char **out)
{
	size_t bytes;
	if (!w || !h || w > 65535 || h > 65535)
		return SIMPLEIMG_ERR_BITSTREAM;
	bytes = (size_t)w * h * 3;
	*out = (unsigned char *)malloc(bytes);
	if (!*out)
		return SIMPLEIMG_ERR_MEMORY;
	memset(*out, 0, bytes);
	return SIMPLEIMG_OK;
}

/* ------------------------------------------------------------------------- */
/* PCX (ZSoft)                                                               */
/* ------------------------------------------------------------------------- */

/* Unpacks one PCX scanline. The RLE is per scanline in principle but encoders
 * are allowed to let runs cross the boundary, so decoding is driven by the
 * output count and the input position is carried across calls. */
static int pcx_unpack(const unsigned char *data, size_t size, size_t *pos,
                      unsigned char *line, unsigned int line_bytes)
{
	unsigned int done = 0;
	while (done < line_bytes)
	{
		unsigned char b, value;
		unsigned int count;
		if (*pos >= size)
			return SIMPLEIMG_ERR_BITSTREAM;
		b = data[(*pos)++];
		if ((b & 0xC0) == 0xC0)
		{
			count = b & 0x3F;
			if (*pos >= size)
				return SIMPLEIMG_ERR_BITSTREAM;
			value = data[(*pos)++];
		}
		else
		{
			count = 1;
			value = b;
		}
		if (count > line_bytes - done)
			count = line_bytes - done;
		memset(line + done, value, count);
		done += count;
	}
	return SIMPLEIMG_OK;
}

static int decode_pcx(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned int w, h, bpp, planes, bytes_per_line, line_bytes, x, y;
	const unsigned char *palette = NULL;
	unsigned char ega[48];
	unsigned char *line = NULL, *rgb = NULL;
	size_t pos = 128;
	int err;

	if (size < 128 || data[0] != 0x0A)
		return SIMPLEIMG_ERR_BITSTREAM;
	if (data[2] != 1)
		return SIMPLEIMG_ERR_VARIANT; /* 0 would be uncompressed, never produced in practice */

	bpp = data[3];
	{
		unsigned int xmin = data[4] | (data[5] << 8);
		unsigned int ymin = data[6] | (data[7] << 8);
		unsigned int xmax = data[8] | (data[9] << 8);
		unsigned int ymax = data[10] | (data[11] << 8);
		if (xmax < xmin || ymax < ymin)
			return SIMPLEIMG_ERR_BITSTREAM;
		w = xmax - xmin + 1;
		h = ymax - ymin + 1;
	}
	memcpy(ega, data + 16, 48);
	planes = data[65];
	bytes_per_line = data[66] | (data[67] << 8);
	if (!bytes_per_line || !planes || planes > 4)
		return SIMPLEIMG_ERR_VARIANT;
	line_bytes = bytes_per_line * planes;

	/* The 256-colour palette, when there is one, is the last 769 bytes of the
	 * file behind a 0x0C marker. */
	if (bpp == 8 && planes == 1 && size >= 769 && data[size - 769] == 0x0C)
		palette = data + size - 768;

	err = alloc_rgb(w, h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;
	line = (unsigned char *)malloc(line_bytes);
	if (!line)
	{
		free(rgb);
		return SIMPLEIMG_ERR_MEMORY;
	}

	for (y = 0; y < h; y++)
	{
		unsigned char *row = rgb + (size_t)y * w * 3;
		err = pcx_unpack(data, size, &pos, line, line_bytes);
		if (err != SIMPLEIMG_OK)
			goto fail;

		if (bpp == 8 && planes == 3)
		{
			/* Planar within the scanline: all reds, then all greens, then blues */
			for (x = 0; x < w; x++)
			{
				row[x * 3] = line[x];
				row[x * 3 + 1] = line[bytes_per_line + x];
				row[x * 3 + 2] = line[2 * bytes_per_line + x];
			}
		}
		else if (bpp == 8 && planes == 1)
		{
			for (x = 0; x < w; x++)
			{
				unsigned char idx = line[x];
				if (palette)
					memcpy(row + x * 3, palette + idx * 3, 3);
				else
					row[x * 3] = row[x * 3 + 1] = row[x * 3 + 2] = idx;
			}
		}
		else if (bpp == 1)
		{
			/* One bit per plane: the planes together index the 16-entry EGA
			 * palette carried in the header. */
			for (x = 0; x < w; x++)
			{
				unsigned int p, idx = 0;
				for (p = 0; p < planes; p++)
				{
					const unsigned char *pl = line + p * bytes_per_line;
					if (pl[x >> 3] & (0x80 >> (x & 7)))
						idx |= 1u << p;
				}
				if (planes == 1)
				{
					/* Bilevel: black and white rather than the palette, which
					 * monochrome writers do not fill in. */
					unsigned char v = idx ? 255 : 0;
					row[x * 3] = row[x * 3 + 1] = row[x * 3 + 2] = v;
				}
				else
				{
					memcpy(row + x * 3, ega + (idx & 15) * 3, 3);
				}
			}
		}
		else
		{
			err = SIMPLEIMG_ERR_VARIANT;
			goto fail;
		}
	}

	free(line);
	*out = rgb;
	*width = w;
	*height = h;
	return SIMPLEIMG_OK;

fail:
	free(line);
	free(rgb);
	return err;
}

/* ------------------------------------------------------------------------- */
/* TGA (Truevision)                                                          */
/* ------------------------------------------------------------------------- */

/* Expands one source pixel - BGR, BGRA or grey - to RGB. */
static void tga_pixel_to_rgb(const unsigned char *px, unsigned int depth, unsigned char *dst)
{
	if (depth == 8)
	{
		dst[0] = dst[1] = dst[2] = px[0];
	}
	else if (depth == 16)
	{
		/* 5-5-5 with the top bit as attribute; the 5-bit values are scaled so
		 * that 31 maps to 255 rather than 248. */
		unsigned int v = px[0] | (px[1] << 8);
		unsigned int r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
		dst[0] = (unsigned char)((r * 255 + 15) / 31);
		dst[1] = (unsigned char)((g * 255 + 15) / 31);
		dst[2] = (unsigned char)((b * 255 + 15) / 31);
	}
	else
	{
		dst[0] = px[2];
		dst[1] = px[1];
		dst[2] = px[0];
	}
}

static int decode_tga(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned int id_len, cmap_type, type, cmap_len, cmap_entry, w, h, depth, descriptor;
	unsigned int bytes_pp, x, y, top_origin, right_origin;
	const unsigned char *cmap = NULL;
	unsigned char *rgb = NULL;
	size_t pos;
	int err, rle;

	if (size < 18)
		return SIMPLEIMG_ERR_BITSTREAM;
	id_len = data[0];
	cmap_type = data[1];
	type = data[2];
	cmap_len = data[5] | (data[6] << 8);
	cmap_entry = data[7];
	w = data[12] | (data[13] << 8);
	h = data[14] | (data[15] << 8);
	depth = data[16];
	descriptor = data[17];
	top_origin = (descriptor & 0x20) != 0;
	right_origin = (descriptor & 0x10) != 0;

	rle = (type == 9 || type == 10 || type == 11);
	if (type != 1 && type != 2 && type != 3 && !rle)
		return SIMPLEIMG_ERR_VARIANT;
	if (depth != 8 && depth != 16 && depth != 24 && depth != 32)
		return SIMPLEIMG_ERR_VARIANT;
	bytes_pp = depth / 8;

	pos = 18 + id_len;
	if (cmap_type)
	{
		unsigned int entry_bytes = (cmap_entry + 7) / 8;
		if (cmap_entry != 15 && cmap_entry != 16 && cmap_entry != 24 && cmap_entry != 32)
			return SIMPLEIMG_ERR_VARIANT;
		cmap = data + pos;
		if (pos + (size_t)cmap_len * entry_bytes > size)
			return SIMPLEIMG_ERR_BITSTREAM;
		pos += (size_t)cmap_len * entry_bytes;
	}

	err = alloc_rgb(w, h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;

	{
		/* Colour-mapped images index the palette, so the pixel size on disk and
		 * the size of the value it expands to differ; both are needed. */
		const unsigned int mapped = (type == 1 || type == 9);
		const unsigned int cmap_bytes = cmap ? (cmap_entry + 7) / 8 : 0;
		unsigned char run_pixel[4];
		unsigned int run_left = 0, run_is_raw = 0;

		for (y = 0; y < h; y++)
		{
			unsigned int dst_y = top_origin ? y : (h - 1 - y);
			unsigned char *row = rgb + (size_t)dst_y * w * 3;
			for (x = 0; x < w; x++)
			{
				unsigned int dst_x = right_origin ? (w - 1 - x) : x;
				unsigned char px[4];

				if (rle && run_left == 0)
				{
					unsigned char hdr;
					if (pos >= size)
					{
						err = SIMPLEIMG_ERR_BITSTREAM;
						goto fail;
					}
					hdr = data[pos++];
					run_left = (hdr & 0x7F) + 1;
					run_is_raw = (hdr & 0x80) == 0;
					if (!run_is_raw)
					{
						if (pos + bytes_pp > size)
						{
							err = SIMPLEIMG_ERR_BITSTREAM;
							goto fail;
						}
						memcpy(run_pixel, data + pos, bytes_pp);
						pos += bytes_pp;
					}
				}

				if (rle && !run_is_raw)
				{
					memcpy(px, run_pixel, bytes_pp);
				}
				else
				{
					if (pos + bytes_pp > size)
					{
						err = SIMPLEIMG_ERR_BITSTREAM;
						goto fail;
					}
					memcpy(px, data + pos, bytes_pp);
					pos += bytes_pp;
				}
				if (rle)
					run_left--;

				if (mapped)
				{
					unsigned int idx = px[0] | (bytes_pp > 1 ? (px[1] << 8) : 0);
					if (!cmap || idx >= cmap_len)
					{
						err = SIMPLEIMG_ERR_BITSTREAM;
						goto fail;
					}
					tga_pixel_to_rgb(cmap + (size_t)idx * cmap_bytes,
					                 cmap_entry == 15 ? 16 : cmap_entry,
					                 row + dst_x * 3);
				}
				else
				{
					tga_pixel_to_rgb(px, depth, row + dst_x * 3);
				}
			}
		}
	}

	*out = rgb;
	*width = w;
	*height = h;
	return SIMPLEIMG_OK;

fail:
	free(rgb);
	return err;
}

/* ------------------------------------------------------------------------- */
/* SGI / RGB (Silicon Graphics)                                              */
/* ------------------------------------------------------------------------- */

static unsigned int be16(const unsigned char *p) { return (unsigned int)(p[0] << 8) | p[1]; }
static unsigned long be32(const unsigned char *p)
{
	return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
	       ((unsigned long)p[2] << 8) | p[3];
}

/* One RLE-compressed SGI scanline: a count byte whose low 7 bits give the
 * length and whose top bit selects literal bytes over a repeated one; a zero
 * count ends the line. */
static int sgi_rle_row(const unsigned char *data, size_t size, size_t offset, size_t length,
                       unsigned char *row, unsigned int xsize)
{
	size_t p = offset, end = offset + length;
	unsigned int done = 0;
	if (end > size || offset > size)
		return SIMPLEIMG_ERR_BITSTREAM;
	while (p < end)
	{
		unsigned char b = data[p++];
		unsigned int count = b & 0x7F;
		if (!count)
			break;
		if (count > xsize - done)
			count = xsize - done;
		if (b & 0x80)
		{
			if (p + count > end)
				return SIMPLEIMG_ERR_BITSTREAM;
			memcpy(row + done, data + p, count);
			p += count;
		}
		else
		{
			if (p >= end)
				return SIMPLEIMG_ERR_BITSTREAM;
			memset(row + done, data[p++], count);
		}
		done += count;
		if (done >= xsize)
			break;
	}
	return SIMPLEIMG_OK;
}

static int decode_sgi(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned int storage, bpc, dimension, w, h, channels, c, y, x;
	unsigned char *rgb = NULL, *row = NULL;
	int err;

	if (size < 512 || be16(data) != 474)
		return SIMPLEIMG_ERR_BITSTREAM;
	storage = data[2];
	bpc = data[3];
	dimension = be16(data + 4);
	w = be16(data + 6);
	h = be16(data + 8);
	channels = be16(data + 10);

	if (bpc != 1)
		return SIMPLEIMG_ERR_VARIANT; /* 16-bit-per-channel SGI images */
	if (dimension == 1)
		h = 1;
	if (dimension < 3)
		channels = 1;
	if (channels != 1 && channels != 3 && channels != 4)
		return SIMPLEIMG_ERR_VARIANT;

	err = alloc_rgb(w, h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;
	row = (unsigned char *)malloc(w);
	if (!row)
	{
		free(rgb);
		return SIMPLEIMG_ERR_MEMORY;
	}

	for (c = 0; c < channels && c < 3; c++)
	{
		for (y = 0; y < h; y++)
		{
			/* SGI stores rows bottom-up. */
			unsigned char *dst = rgb + (size_t)(h - 1 - y) * w * 3;
			unsigned int index = c * h + y;

			memset(row, 0, w);
			if (storage == 0)
			{
				size_t offset = 512 + (size_t)index * w;
				if (offset + w > size)
				{
					err = SIMPLEIMG_ERR_BITSTREAM;
					goto fail;
				}
				memcpy(row, data + offset, w);
			}
			else if (storage == 1)
			{
				size_t table = 512;
				size_t n = (size_t)h * channels;
				size_t off_pos = table + (size_t)index * 4;
				size_t len_pos = table + n * 4 + (size_t)index * 4;
				if (len_pos + 4 > size)
				{
					err = SIMPLEIMG_ERR_BITSTREAM;
					goto fail;
				}
				err = sgi_rle_row(data, size, (size_t)be32(data + off_pos),
				                  (size_t)be32(data + len_pos), row, w);
				if (err != SIMPLEIMG_OK)
					goto fail;
			}
			else
			{
				err = SIMPLEIMG_ERR_VARIANT;
				goto fail;
			}

			if (channels == 1)
			{
				for (x = 0; x < w; x++)
					dst[x * 3] = dst[x * 3 + 1] = dst[x * 3 + 2] = row[x];
			}
			else
			{
				for (x = 0; x < w; x++)
					dst[x * 3 + c] = row[x];
			}
		}
	}

	free(row);
	*out = rgb;
	*width = w;
	*height = h;
	return SIMPLEIMG_OK;

fail:
	free(row);
	free(rgb);
	return err;
}

/* ------------------------------------------------------------------------- */
/* PNM (PBM / PGM / PPM, ASCII and binary)                                   */
/* ------------------------------------------------------------------------- */

static int pnm_is_space(unsigned char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

/* Reads one header field, skipping whitespace and '#' comments. */
static int pnm_next_int(const unsigned char *data, size_t size, size_t *pos, unsigned long *value)
{
	unsigned long v = 0;
	int digits = 0;
	while (*pos < size)
	{
		unsigned char c = data[*pos];
		if (pnm_is_space(c))
		{
			(*pos)++;
		}
		else if (c == '#')
		{
			while (*pos < size && data[*pos] != '\n')
				(*pos)++;
		}
		else
		{
			break;
		}
	}
	while (*pos < size && data[*pos] >= '0' && data[*pos] <= '9')
	{
		v = v * 10 + (unsigned long)(data[(*pos)++] - '0');
		if (v > 0xFFFFFFFFuL)
			return SIMPLEIMG_ERR_BITSTREAM;
		digits++;
	}
	if (!digits)
		return SIMPLEIMG_ERR_BITSTREAM;
	*value = v;
	return SIMPLEIMG_OK;
}

/* PAM (P7): a header of "KEYWORD value" lines up to ENDHDR, then binary
 * tuples. DEPTH says how many samples a tuple has: 1 (grey or black and
 * white), 2 (the same plus alpha), 3 (RGB) or 4 (RGB plus alpha). Alpha is
 * dropped, as everywhere in this file. Unlike PBM, a BLACKANDWHITE sample of
 * 1 is white: PAM samples are intensities. */
static int decode_pam(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned long w = 0, h = 0, depth = 0, maxval = 0;
	unsigned char *rgb = NULL;
	size_t pos = 2, bps, need, x, y;
	int err, ended = 0;

	while (pos < size && !ended)
	{
		size_t line = pos, end = pos;
		while (end < size && data[end] != '\n')
			end++;
		pos = end < size ? end + 1 : end;
		while (line < end && pnm_is_space(data[line]))
			line++;
		if (line >= end || data[line] == '#')
			continue;
#define PAM_KEY(k) (end - line >= sizeof(k) - 1 && !memcmp(data + line, k, sizeof(k) - 1) && \
                    (end - line == sizeof(k) - 1 || pnm_is_space(data[line + sizeof(k) - 1])))
		if (PAM_KEY("ENDHDR"))
			ended = 1;
		else if (PAM_KEY("TUPLTYPE"))
			continue; /* DEPTH is what decides the layout */
		else
		{
			unsigned long *field = NULL;
			size_t vpos;
			unsigned long v;
			if (PAM_KEY("WIDTH"))
				field = &w, vpos = line + 5;
			else if (PAM_KEY("HEIGHT"))
				field = &h, vpos = line + 6;
			else if (PAM_KEY("DEPTH"))
				field = &depth, vpos = line + 5;
			else if (PAM_KEY("MAXVAL"))
				field = &maxval, vpos = line + 6;
			else
				return SIMPLEIMG_ERR_BITSTREAM;
			if (pnm_next_int(data, end, &vpos, &v) != SIMPLEIMG_OK)
				return SIMPLEIMG_ERR_BITSTREAM;
			*field = v;
		}
#undef PAM_KEY
	}
	if (!ended || !maxval || maxval > 65535)
		return SIMPLEIMG_ERR_BITSTREAM;
	if (depth < 1 || depth > 4)
		return SIMPLEIMG_ERR_VARIANT;

	err = alloc_rgb((unsigned int)w, (unsigned int)h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;
	bps = maxval > 255 ? 2 : 1;
	need = (size_t)w * h * depth * bps;
	if (pos + need > size)
	{
		free(rgb);
		return SIMPLEIMG_ERR_BITSTREAM;
	}
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			const unsigned char *t = data + pos + ((size_t)y * w + x) * depth * bps;
			unsigned char *dst = rgb + ((size_t)y * w + x) * 3;
			unsigned int k, colour = depth >= 3 ? 3 : 1;
			for (k = 0; k < 3; k++)
			{
				const unsigned char *smp = t + (colour == 3 ? k : 0) * bps;
				unsigned long raw = bps == 2 ? ((unsigned long)smp[0] << 8 | smp[1]) : smp[0];
				if (raw > maxval)
					raw = maxval;
				dst[k] = (unsigned char)(maxval == 255 ? raw : (raw * 255 + maxval / 2) / maxval);
			}
		}

	*out = rgb;
	*width = (unsigned int)w;
	*height = (unsigned int)h;
	return SIMPLEIMG_OK;
}

static int decode_pnm(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned long w, h, maxval = 1;
	unsigned int type, x, y, samples, sixteen;
	unsigned char *rgb = NULL;
	size_t pos = 2;
	int err;

	if (size >= 3 && data[0] == 'P' && data[1] == '7')
		return decode_pam(data, size, out, width, height);
	if (size < 3 || data[0] != 'P' || data[1] < '1' || data[1] > '6')
		return SIMPLEIMG_ERR_BITSTREAM;
	type = data[1] - '0';

	if (pnm_next_int(data, size, &pos, &w) != SIMPLEIMG_OK)
		return SIMPLEIMG_ERR_BITSTREAM;
	if (pnm_next_int(data, size, &pos, &h) != SIMPLEIMG_OK)
		return SIMPLEIMG_ERR_BITSTREAM;
	if (type != 1 && type != 4)
	{
		if (pnm_next_int(data, size, &pos, &maxval) != SIMPLEIMG_OK || !maxval || maxval > 65535)
			return SIMPLEIMG_ERR_BITSTREAM;
	}
	/* Binary sample data starts after exactly one whitespace byte. */
	if (type >= 4)
	{
		if (pos >= size || !pnm_is_space(data[pos]))
			return SIMPLEIMG_ERR_BITSTREAM;
		pos++;
	}

	samples = (type == 3 || type == 6) ? 3 : 1;
	sixteen = (maxval > 255);

	err = alloc_rgb((unsigned int)w, (unsigned int)h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;

	if (type == 4)
	{
		/* Binary bitmap: rows padded to a byte, and a set bit means black. */
		size_t stride = (w + 7) / 8;
		if (pos + stride * h > size)
		{
			err = SIMPLEIMG_ERR_BITSTREAM;
			goto fail;
		}
		for (y = 0; y < h; y++)
		{
			const unsigned char *src = data + pos + (size_t)y * stride;
			unsigned char *row = rgb + (size_t)y * w * 3;
			for (x = 0; x < w; x++)
			{
				unsigned char v = (src[x >> 3] & (0x80 >> (x & 7))) ? 0 : 255;
				row[x * 3] = row[x * 3 + 1] = row[x * 3 + 2] = v;
			}
		}
	}
	else if (type == 5 || type == 6)
	{
		size_t need = (size_t)w * h * samples * (sixteen ? 2 : 1);
		if (pos + need > size)
		{
			err = SIMPLEIMG_ERR_BITSTREAM;
			goto fail;
		}
		for (y = 0; y < h; y++)
		{
			unsigned char *row = rgb + (size_t)y * w * 3;
			for (x = 0; x < w; x++)
			{
				unsigned int s;
				unsigned char v[3];
				for (s = 0; s < samples; s++)
				{
					size_t off = pos + (((size_t)y * w + x) * samples + s) * (sixteen ? 2 : 1);
					unsigned long raw = sixteen ? ((unsigned long)data[off] << 8 | data[off + 1])
					                            : data[off];
					v[s] = (unsigned char)(maxval == 255 ? raw : (raw * 255 + maxval / 2) / maxval);
				}
				if (samples == 1)
					row[x * 3] = row[x * 3 + 1] = row[x * 3 + 2] = v[0];
				else
					memcpy(row + x * 3, v, 3);
			}
		}
	}
	else
	{
		/* ASCII variants: P1 stores one 0/1 per pixel where 1 is black, P2 and
		 * P3 store decimal samples. */
		for (y = 0; y < h; y++)
		{
			unsigned char *row = rgb + (size_t)y * w * 3;
			for (x = 0; x < w; x++)
			{
				unsigned int s;
				unsigned char v[3];
				for (s = 0; s < samples; s++)
				{
					unsigned long raw;
					if (pnm_next_int(data, size, &pos, &raw) != SIMPLEIMG_OK)
					{
						err = SIMPLEIMG_ERR_BITSTREAM;
						goto fail;
					}
					if (type == 1)
						v[s] = raw ? 0 : 255;
					else
						v[s] = (unsigned char)(maxval == 255 ? raw : (raw * 255 + maxval / 2) / maxval);
				}
				if (samples == 1)
					row[x * 3] = row[x * 3 + 1] = row[x * 3 + 2] = v[0];
				else
					memcpy(row + x * 3, v, 3);
			}
		}
	}

	*out = rgb;
	*width = (unsigned int)w;
	*height = (unsigned int)h;
	return SIMPLEIMG_OK;

fail:
	free(rgb);
	return err;
}

/* ------------------------------------------------------------------------- */
/* XBM (X11 bitmap)                                                          */
/* ------------------------------------------------------------------------- */

/* An XBM file is a C fragment: two (sometimes four) #defines and an array of
 * byte literals. Only the trailing "_width"/"_height" of the define names is
 * meaningful, the prefix being the image name, so the parser matches on those
 * suffixes rather than on a fixed name. */
static int xbm_find_define(const unsigned char *data, size_t size, const char *suffix,
                           unsigned long *value)
{
	size_t i, slen = strlen(suffix);
	for (i = 0; i + 7 < size; i++)
	{
		size_t j;
		if (memcmp(data + i, "#define", 7) != 0)
			continue;
		j = i + 7;
		while (j < size && data[j] != '\n')
			j++;
		/* scan back from end of line for the suffix, then take the number */
		{
			size_t line_end = j, k;
			for (k = i + 7; k + slen <= line_end; k++)
			{
				if (memcmp(data + k, suffix, slen) == 0)
				{
					size_t p = k + slen;
					unsigned long v = 0;
					int digits = 0;
					while (p < line_end && pnm_is_space(data[p]))
						p++;
					while (p < line_end && data[p] >= '0' && data[p] <= '9')
					{
						v = v * 10 + (unsigned long)(data[p++] - '0');
						digits++;
					}
					if (digits)
					{
						*value = v;
						return 1;
					}
				}
			}
		}
		i = j;
	}
	return 0;
}

static int decode_xbm(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned long w = 0, h = 0;
	unsigned char *rgb = NULL;
	size_t pos, stride, x, y;
	int err;

	if (!xbm_find_define(data, size, "_width", &w) ||
	    !xbm_find_define(data, size, "_height", &h))
		return SIMPLEIMG_ERR_BITSTREAM;

	/* data starts after the opening brace of the array */
	for (pos = 0; pos < size && data[pos] != '{'; pos++)
		;
	if (pos >= size)
		return SIMPLEIMG_ERR_BITSTREAM;
	pos++;

	err = alloc_rgb((unsigned int)w, (unsigned int)h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;

	stride = (w + 7) / 8;
	for (y = 0; y < h; y++)
	{
		unsigned char *row = rgb + (size_t)y * w * 3;
		for (x = 0; x < stride; x++)
		{
			unsigned long byte = 0;
			int digits = 0;
			/* skip to the next "0x.." literal */
			while (pos < size && data[pos] != 'x' && data[pos] != 'X' && data[pos] != '}')
				pos++;
			if (pos >= size || data[pos] == '}')
			{
				err = SIMPLEIMG_ERR_BITSTREAM;
				goto fail;
			}
			pos++;
			while (pos < size)
			{
				unsigned char c = data[pos];
				int d;
				if (c >= '0' && c <= '9')
					d = c - '0';
				else if (c >= 'a' && c <= 'f')
					d = c - 'a' + 10;
				else if (c >= 'A' && c <= 'F')
					d = c - 'A' + 10;
				else
					break;
				byte = byte * 16 + (unsigned long)d;
				digits++;
				pos++;
			}
			if (!digits)
			{
				err = SIMPLEIMG_ERR_BITSTREAM;
				goto fail;
			}
			/* XBM packs bits least-significant first. Polarity: a set bit is
			 * *white* here, the opposite of PBM. That is what Pillow does in
			 * both directions, and the sample in test_signals was written by
			 * Pillow - its PBM and XBM renderings of the same picture agree
			 * pixel for pixel, with the two files carrying inverted bits. Be
			 * aware that the X11 reading of the format calls a set bit the
			 * foreground, which some tools render as black; no second XBM
			 * decoder was available here to arbitrate. */
			{
				size_t bit;
				for (bit = 0; bit < 8; bit++)
				{
					size_t px = x * 8 + bit;
					unsigned char v;
					if (px >= w)
						break;
					v = (byte & (1uL << bit)) ? 255 : 0;
					row[px * 3] = row[px * 3 + 1] = row[px * 3 + 2] = v;
				}
			}
		}
	}

	*out = rgb;
	*width = (unsigned int)w;
	*height = (unsigned int)h;
	return SIMPLEIMG_OK;

fail:
	free(rgb);
	return err;
}

/* ------------------------------------------------------------------------- */
/* XPM (X11 pixmap, version 3)                                               */
/* ------------------------------------------------------------------------- */

#include "xpm_colors.h"

/* The next C string literal of the file, from *pos: its bounds in *s and *len. */
static int xpm_next_string(const unsigned char *data, size_t size, size_t *pos,
                           const unsigned char **s, size_t *len)
{
	size_t p = *pos, start;
	while (p < size && data[p] != '"')
	{
		/* skip comments, which may contain quotes */
		if (data[p] == '/' && p + 1 < size && data[p + 1] == '*')
		{
			p += 2;
			while (p + 1 < size && !(data[p] == '*' && data[p + 1] == '/'))
				p++;
			p += 2;
			continue;
		}
		p++;
	}
	if (p >= size)
		return SIMPLEIMG_ERR_BITSTREAM;
	start = ++p;
	while (p < size && data[p] != '"')
		p++;
	if (p >= size)
		return SIMPLEIMG_ERR_BITSTREAM;
	*s = data + start;
	*len = p - start;
	*pos = p + 1;
	return SIMPLEIMG_OK;
}

static int hexval(unsigned char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c = (unsigned char)ascii_tolower(c);
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return -1;
}

/* A colour value: #RGB, #RRGGBB, #RRRGGGBBB or #RRRRGGGGBBBB, "None" (shown
 * black, alpha being dropped), or an X11 colour name. As X11's XParseColor
 * reads them, the hex digits are the most significant bits of each channel:
 * #F00 is 0xF0 red, not 0xFF. Names are matched as X11 matches them, without
 * regard to case or spaces ("light blue" is LightBlue), and "grey" is
 * "gray". */
static int xpm_parse_colour(const unsigned char *v, size_t len, unsigned int *rgb)
{
	if (len >= 1 && v[0] == '#')
	{
		size_t digits = len - 1, per, k, i;
		unsigned int out = 0;
		if (digits == 0 || digits % 3 || digits > 12)
			return SIMPLEIMG_ERR_BITSTREAM;
		per = digits / 3;
		for (k = 0; k < 3; k++)
		{
			unsigned int c = 0;
			for (i = 0; i < per; i++)
			{
				int d = hexval(v[1 + k * per + i]);
				if (d < 0)
					return SIMPLEIMG_ERR_BITSTREAM;
				c = c * 16 + (unsigned int)d;
			}
			/* the top 8 bits of a 4 * per bit value */
			if (per == 1)
				c <<= 4;
			else
				c >>= 4 * (per - 2);
			out = out << 8 | (c & 0xFF);
		}
		*rgb = out;
		return SIMPLEIMG_OK;
	}
	if (len == 4 && ascii_tolower(v[0]) == 'n' && ascii_tolower(v[1]) == 'o' &&
	    ascii_tolower(v[2]) == 'n' && ascii_tolower(v[3]) == 'e')
	{
		*rgb = 0;
		return SIMPLEIMG_OK;
	}
	{
		char name[64];
		size_t i, n = 0;
		int lo = 0, hi = (int)(sizeof(xpm_colors) / sizeof(xpm_colors[0])) - 1;
		for (i = 0; i < len; i++)
		{
			if (v[i] == ' ' || v[i] == '\t')
				continue;
			if (n + 1 >= sizeof(name))
				return SIMPLEIMG_ERR_COLOUR;
			name[n++] = (char)ascii_tolower(v[i]);
		}
		for (i = 0; i + 4 <= n; i++)
			if (!memcmp(name + i, "grey", 4))
				name[i + 2] = 'a';
		v = (const unsigned char *)name;
		len = n;
		while (lo <= hi)
		{
			int mid = (lo + hi) / 2, cmp = 0;
			const char *n = xpm_colors[mid].name;
			size_t i;
			for (i = 0; i < len && n[i]; i++)
			{
				cmp = ascii_tolower(v[i]) - ascii_tolower((unsigned char)n[i]);
				if (cmp)
					break;
			}
			if (!cmp)
				cmp = (i < len) ? 1 : (n[i] ? -1 : 0);
			if (!cmp)
			{
				*rgb = xpm_colors[mid].rgb;
				return SIMPLEIMG_OK;
			}
			if (cmp < 0)
				hi = mid - 1;
			else
				lo = mid + 1;
		}
	}
	return SIMPLEIMG_ERR_COLOUR;
}

/* Finds the value of one key ("c", "g", "g4", "m" or "s") in a colour line:
 * the tokens after the pixel characters alternate key and value, and a value
 * may hold spaces ("light blue"), so it runs to the next known key. */
static int xpm_key_value(const unsigned char *s, size_t len, const char *key,
                         const unsigned char **v, size_t *vlen)
{
	static const char *keys[] = {"c", "g", "g4", "m", "s"};
	size_t p = 0, klen = strlen(key);
	while (p < len)
	{
		size_t ts, te, k;
		while (p < len && (s[p] == ' ' || s[p] == '\t'))
			p++;
		ts = p;
		while (p < len && s[p] != ' ' && s[p] != '\t')
			p++;
		te = p;
		if (te == ts)
			break;
		for (k = 0; k < sizeof(keys) / sizeof(keys[0]); k++)
			if (te - ts == strlen(keys[k]) && !memcmp(s + ts, keys[k], te - ts))
				break;
		if (k == sizeof(keys) / sizeof(keys[0]))
			continue; /* part of a previous value */
		{
			/* the value: tokens up to the next key */
			size_t vs, ve, q = p;
			while (q < len && (s[q] == ' ' || s[q] == '\t'))
				q++;
			vs = ve = q;
			while (q < len)
			{
				size_t a, b, j, is_key = 0;
				while (q < len && (s[q] == ' ' || s[q] == '\t'))
					q++;
				a = q;
				while (q < len && s[q] != ' ' && s[q] != '\t')
					q++;
				b = q;
				if (a == b)
					break;
				for (j = 0; j < sizeof(keys) / sizeof(keys[0]); j++)
					if (b - a == strlen(keys[j]) && !memcmp(s + a, keys[j], b - a))
						is_key = 1;
				if (is_key)
				{
					q = a;
					break;
				}
				ve = b;
			}
			if (te - ts == klen && !memcmp(s + ts, key, klen) && ve > vs)
			{
				*v = s + vs;
				*vlen = ve - vs;
				return 1;
			}
			p = q;
		}
	}
	return 0;
}

static int decode_xpm(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	const unsigned char *s;
	size_t len, pos = 0, i, x, y;
	unsigned long w, h, ncolors, cpp;
	unsigned char *rgb = NULL;
	unsigned int *colours = NULL;
	unsigned char *codes = NULL; /* ncolors * cpp characters */
	int err;

	if (size < 9 || memcmp(data, "/* XPM */", 9) != 0)
		return SIMPLEIMG_ERR_BITSTREAM;
	/* skip to the array, past the C declaration's own "char *name[]" */
	for (; pos < size && data[pos] != '{'; pos++)
		;
	if ((err = xpm_next_string(data, size, &pos, &s, &len)) != SIMPLEIMG_OK)
		return err;
	{
		size_t p = 0;
		unsigned long *f[4] = {&w, &h, &ncolors, &cpp};
		int k;
		for (k = 0; k < 4; k++)
			if (pnm_next_int(s, len, &p, f[k]) != SIMPLEIMG_OK)
				return SIMPLEIMG_ERR_BITSTREAM;
	}
	if (!ncolors || ncolors > 1u << 20 || !cpp || cpp > 8)
		return SIMPLEIMG_ERR_BITSTREAM;

	colours = (unsigned int *)malloc(ncolors * sizeof(unsigned int));
	codes = (unsigned char *)malloc(ncolors * cpp);
	if (!colours || !codes)
	{
		err = SIMPLEIMG_ERR_MEMORY;
		goto fail;
	}
	for (i = 0; i < ncolors; i++)
	{
		const unsigned char *v;
		size_t vlen;
		if ((err = xpm_next_string(data, size, &pos, &s, &len)) != SIMPLEIMG_OK)
			goto fail;
		if (len < cpp)
		{
			err = SIMPLEIMG_ERR_BITSTREAM;
			goto fail;
		}
		memcpy(codes + i * cpp, s, cpp);
		/* the colour visual first, then the greyscale ones, then mono */
		if (!xpm_key_value(s + cpp, len - cpp, "c", &v, &vlen) &&
		    !xpm_key_value(s + cpp, len - cpp, "g", &v, &vlen) &&
		    !xpm_key_value(s + cpp, len - cpp, "g4", &v, &vlen) &&
		    !xpm_key_value(s + cpp, len - cpp, "m", &v, &vlen))
		{
			err = SIMPLEIMG_ERR_BITSTREAM;
			goto fail;
		}
		if ((err = xpm_parse_colour(v, vlen, &colours[i])) != SIMPLEIMG_OK)
			goto fail;
	}

	err = alloc_rgb((unsigned int)w, (unsigned int)h, &rgb);
	if (err != SIMPLEIMG_OK)
		goto fail;
	{
		/* one character per pixel: a direct table; longer codes: a search */
		int direct[256];
		if (cpp == 1)
		{
			for (i = 0; i < 256; i++)
				direct[i] = -1;
			for (i = 0; i < ncolors; i++)
				direct[codes[i]] = (int)i;
		}
		for (y = 0; y < h; y++)
		{
			unsigned char *row = rgb + y * w * 3;
			if ((err = xpm_next_string(data, size, &pos, &s, &len)) != SIMPLEIMG_OK)
				goto fail;
			if (len < w * cpp)
			{
				err = SIMPLEIMG_ERR_BITSTREAM;
				goto fail;
			}
			for (x = 0; x < w; x++)
			{
				long idx = -1;
				if (cpp == 1)
					idx = direct[s[x]];
				else
				{
					for (i = 0; i < ncolors; i++)
						if (!memcmp(codes + i * cpp, s + x * cpp, cpp))
						{
							idx = (long)i;
							break;
						}
				}
				if (idx < 0)
				{
					err = SIMPLEIMG_ERR_BITSTREAM;
					goto fail;
				}
				row[x * 3] = (unsigned char)(colours[idx] >> 16);
				row[x * 3 + 1] = (unsigned char)(colours[idx] >> 8);
				row[x * 3 + 2] = (unsigned char)colours[idx];
			}
		}
	}
	free(colours);
	free(codes);
	*out = rgb;
	*width = (unsigned int)w;
	*height = (unsigned int)h;
	return SIMPLEIMG_OK;

fail:
	free(colours);
	free(codes);
	free(rgb);
	return err;
}

/* ------------------------------------------------------------------------- */
/* XWD (X Window Dump, version 7)                                            */
/* ------------------------------------------------------------------------- */

static unsigned long rd32(const unsigned char *p, int be)
{
	return be ? be32(p) : ((unsigned long)p[3] << 24) | ((unsigned long)p[2] << 16) |
	                          ((unsigned long)p[1] << 8) | p[0];
}

/* Scales the bits a mask selects to 8 bits, by repeating them - 5 bits abcde
 * become abcdeabc - so that both ends of the range map to 0 and 255. Wider
 * fields keep their top 8 bits. */
static unsigned char mask_to8(unsigned long pixel, unsigned long mask)
{
	unsigned long v, acc;
	unsigned int n = 0, total;
	if (!mask)
		return 0;
	while (!(mask & 1))
	{
		mask >>= 1;
		pixel >>= 1;
	}
	v = pixel & mask;
	while (mask)
	{
		n++;
		mask >>= 1;
	}
	if (n >= 8)
		return (unsigned char)(v >> (n - 8));
	for (acc = v, total = n; total < 8; total += n)
		acc = (acc << n) | v;
	return (unsigned char)(acc >> (total - 8));
}

static int decode_xwd(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned long header_size, format, depth, w, h, byte_order, bit_order, bpp, bpl, vclass;
	unsigned long rmask, gmask, bmask, ncolors;
	unsigned char *rgb = NULL;
	unsigned int cmap[256];
	size_t pos, x, y;
	int be, err;

	if (size < 100)
		return SIMPLEIMG_ERR_BITSTREAM;
	/* The header is in the byte order of the machine that wrote it; the
	 * version field, always 7, tells which. */
	if (be32(data + 4) == 7)
		be = 1;
	else if (rd32(data + 4, 0) == 7)
		be = 0;
	else
		return SIMPLEIMG_ERR_BITSTREAM;
	header_size = rd32(data, be);
	format = rd32(data + 8, be);
	depth = rd32(data + 12, be);
	w = rd32(data + 16, be);
	h = rd32(data + 20, be);
	byte_order = rd32(data + 28, be);
	bit_order = rd32(data + 36, be);
	bpp = rd32(data + 44, be);
	bpl = rd32(data + 48, be);
	vclass = rd32(data + 52, be);
	rmask = rd32(data + 56, be);
	gmask = rd32(data + 60, be);
	bmask = rd32(data + 64, be);
	ncolors = rd32(data + 76, be);

	if (header_size < 100 || header_size > size)
		return SIMPLEIMG_ERR_BITSTREAM;
	/* ZPixmap only; XYBitmap/XYPixmap store bit planes one after the other */
	if (format != 2)
		return SIMPLEIMG_ERR_VARIANT;
	if (bpp != 1 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)
		return SIMPLEIMG_ERR_VARIANT;
	if (bpl < (w * bpp + 7) / 8 || ncolors > 65536)
		return SIMPLEIMG_ERR_BITSTREAM;

	/* The colour map: 12-byte entries (pixel, red, green, blue as 16 bits,
	 * flags, pad), in the header's byte order. */
	pos = header_size;
	if (pos + ncolors * 12 > size)
		return SIMPLEIMG_ERR_BITSTREAM;
	memset(cmap, 0, sizeof(cmap));
	for (x = 0; x < 256; x++)
		cmap[x] = (unsigned int)(x * 0x010101); /* grey ramp when there is none */
	for (x = 0; x < ncolors; x++)
	{
		const unsigned char *e = data + pos + x * 12;
		unsigned long px = rd32(e, be);
		unsigned int r = be ? e[4] : e[5], g = be ? e[6] : e[7], b = be ? e[8] : e[9];
		if (px < 256)
			cmap[px] = (r << 16) | (g << 8) | b;
	}
	pos += ncolors * 12;
	if (pos + bpl * h > size)
		return SIMPLEIMG_ERR_BITSTREAM;

	err = alloc_rgb((unsigned int)w, (unsigned int)h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;
	for (y = 0; y < h; y++)
	{
		const unsigned char *line = data + pos + y * bpl;
		unsigned char *row = rgb + y * w * 3;
		for (x = 0; x < w; x++)
		{
			unsigned long px = 0;
			unsigned int c;
			size_t k, nb = bpp / 8;
			if (bpp == 1)
			{
				unsigned int bit = bit_order ? 7 - (x & 7) : (x & 7);
				px = (line[x >> 3] >> bit) & 1;
			}
			else
				for (k = 0; k < nb; k++)
					px |= (unsigned long)line[x * nb + k] << (8 * (byte_order ? nb - 1 - k : k));

			if (vclass >= 4)
			{
				/* TrueColor and DirectColor: the masks give the channels */
				row[x * 3] = mask_to8(px, rmask);
				row[x * 3 + 1] = mask_to8(px, gmask);
				row[x * 3 + 2] = mask_to8(px, bmask);
				continue;
			}
			if (bpp == 1 && !ncolors)
			{
				/* a bilevel StaticGray dump without a colour map: a set bit is
				 * black, as ffmpeg (the only other reader at hand, which also
				 * writes such files) reads it */
				c = px ? 0 : 0xFFFFFF;
			}
			else if (bpp <= 8)
				c = cmap[px];
			else
			{
				free(rgb);
				return SIMPLEIMG_ERR_VARIANT;
			}
			row[x * 3] = (unsigned char)(c >> 16);
			row[x * 3 + 1] = (unsigned char)(c >> 8);
			row[x * 3 + 2] = (unsigned char)c;
		}
	}
	(void)depth;
	*out = rgb;
	*width = (unsigned int)w;
	*height = (unsigned int)h;
	return SIMPLEIMG_OK;
}

/* ------------------------------------------------------------------------- */
/* Sun Raster                                                                */
/* ------------------------------------------------------------------------- */

static int decode_sun(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned long w, h, depth, type, maptype, maplength;
	unsigned char *rgb = NULL, *pixels = NULL;
	const unsigned char *map, *src;
	size_t stride, need, pos, x, y, ncol = 0;
	int err;

	if (size < 32 || be32(data) != 0x59A66A95uL)
		return SIMPLEIMG_ERR_BITSTREAM;
	w = be32(data + 4);
	h = be32(data + 8);
	depth = be32(data + 12);
	type = be32(data + 20);
	maptype = be32(data + 24);
	maplength = be32(data + 28);
	/* 0 old, 1 standard, 2 byte-encoded (RLE), 3 RGB instead of BGR */
	if (type > 3 || (depth != 1 && depth != 8 && depth != 24 && depth != 32))
		return SIMPLEIMG_ERR_VARIANT;
	if (maptype > 1 || (maptype == 1 && (maplength % 3 || maplength > 768)))
		return SIMPLEIMG_ERR_VARIANT;
	if (32 + maplength > size)
		return SIMPLEIMG_ERR_BITSTREAM;
	map = data + 32;
	if (maptype == 1)
		ncol = maplength / 3; /* all the reds, then all the greens, then the blues */
	pos = 32 + maplength;

	err = alloc_rgb((unsigned int)w, (unsigned int)h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;
	/* rows are padded to 16 bits */
	stride = (((size_t)w * depth + 15) / 16) * 2;
	need = stride * h;
	if (type == 2)
	{
		/* 0x80 escapes a run: 0x80 0x00 is one 0x80 byte, 0x80 n v is n + 1 v */
		size_t done = 0;
		pixels = (unsigned char *)malloc(need);
		if (!pixels)
		{
			free(rgb);
			return SIMPLEIMG_ERR_MEMORY;
		}
		while (done < need && pos < size)
		{
			unsigned char b = data[pos++];
			if (b != 0x80)
				pixels[done++] = b;
			else
			{
				size_t n;
				if (pos >= size)
					break;
				n = data[pos++];
				if (n == 0)
					pixels[done++] = 0x80;
				else
				{
					if (pos >= size)
						break;
					for (n = n + 1; n && done < need; n--)
						pixels[done++] = data[pos];
					pos++;
				}
			}
		}
		if (done < need)
		{
			free(pixels);
			free(rgb);
			return SIMPLEIMG_ERR_BITSTREAM;
		}
		src = pixels;
	}
	else
	{
		if (pos + need > size)
		{
			free(rgb);
			return SIMPLEIMG_ERR_BITSTREAM;
		}
		src = data + pos;
	}

	for (y = 0; y < h; y++)
	{
		const unsigned char *line = src + y * stride;
		unsigned char *row = rgb + y * w * 3;
		for (x = 0; x < w; x++)
		{
			unsigned char *d = row + x * 3;
			if (depth == 1 || depth == 8)
			{
				unsigned int v = depth == 1 ? (line[x >> 3] >> (7 - (x & 7))) & 1 : line[x];
				if (ncol)
				{
					if (v >= ncol)
						v = (unsigned int)ncol - 1;
					d[0] = map[v];
					d[1] = map[ncol + v];
					d[2] = map[2 * ncol + v];
				}
				else if (depth == 1)
					/* no colour map: a set bit is black */
					d[0] = d[1] = d[2] = v ? 0 : 255;
				else
					d[0] = d[1] = d[2] = (unsigned char)v;
			}
			else
			{
				/* 24 bits: B G R, or R G B for type 3; 32 bits: a pad byte first */
				const unsigned char *p = line + x * (depth / 8) + (depth == 32 ? 1 : 0);
				if (type == 3)
					d[0] = p[0], d[1] = p[1], d[2] = p[2];
				else
					d[0] = p[2], d[1] = p[1], d[2] = p[0];
				if (ncol)
				{
					/* a colour map on true colour maps each channel */
					d[0] = map[d[0] < ncol ? d[0] : ncol - 1];
					d[1] = map[ncol + (d[1] < ncol ? d[1] : ncol - 1)];
					d[2] = map[2 * ncol + (d[2] < ncol ? d[2] : ncol - 1)];
				}
			}
		}
	}
	free(pixels);
	*out = rgb;
	*width = (unsigned int)w;
	*height = (unsigned int)h;
	return SIMPLEIMG_OK;
}

/* ------------------------------------------------------------------------- */
/* WBMP (Wireless Bitmap, type 0)                                            */
/* ------------------------------------------------------------------------- */

/* A WAP multi-byte integer: 7 bits per byte, high bit set on all but the last. */
static int wbmp_mbi(const unsigned char *data, size_t size, size_t *pos, unsigned long *v)
{
	unsigned long r = 0;
	int n = 0;
	while (*pos < size && n < 5)
	{
		unsigned char b = data[(*pos)++];
		r = (r << 7) | (b & 0x7F);
		n++;
		if (!(b & 0x80))
		{
			*v = r;
			return SIMPLEIMG_OK;
		}
	}
	return SIMPLEIMG_ERR_BITSTREAM;
}

static int decode_wbmp(const unsigned char *data, size_t size,
                       unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned long type, fixed, w, h;
	unsigned char *rgb = NULL;
	size_t pos = 0, stride, x, y;
	int err;

	if (wbmp_mbi(data, size, &pos, &type) != SIMPLEIMG_OK || pos >= size)
		return SIMPLEIMG_ERR_BITSTREAM;
	if (type != 0)
		return SIMPLEIMG_ERR_VARIANT;
	fixed = data[pos++];
	/* extension headers, when bit 7 of the fixed header is set */
	if (fixed & 0x80)
		return SIMPLEIMG_ERR_VARIANT;
	if (wbmp_mbi(data, size, &pos, &w) != SIMPLEIMG_OK || wbmp_mbi(data, size, &pos, &h) != SIMPLEIMG_OK)
		return SIMPLEIMG_ERR_BITSTREAM;
	stride = (w + 7) / 8;
	if (pos + stride * h > size)
		return SIMPLEIMG_ERR_BITSTREAM;
	err = alloc_rgb((unsigned int)w, (unsigned int)h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;
	for (y = 0; y < h; y++)
	{
		const unsigned char *line = data + pos + y * stride;
		unsigned char *row = rgb + y * w * 3;
		for (x = 0; x < w; x++)
		{
			/* a set bit is white */
			unsigned char v = (line[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0;
			row[x * 3] = row[x * 3 + 1] = row[x * 3 + 2] = v;
		}
	}
	*out = rgb;
	*width = (unsigned int)w;
	*height = (unsigned int)h;
	return SIMPLEIMG_OK;
}

/* ------------------------------------------------------------------------- */
/* Radiance HDR (RGBE)                                                       */
/* ------------------------------------------------------------------------- */

/* One RGBE scanline of n pixels into dst (4 bytes a pixel), in any of the
 * three encodings: the "new" run-length scheme (2, 2, then the width, then
 * each component run-length coded on its own), the old one (1, 1, 1, n
 * repeats the previous pixel n times, shifted by 8 for consecutive repeats),
 * and plain pixels. */
static int hdr_scanline(const unsigned char *data, size_t size, size_t *pos, unsigned char *dst, size_t n)
{
	size_t p = *pos, i, k;
	if (n >= 8 && n < 32768 && p + 4 <= size && data[p] == 2 && data[p + 1] == 2 && !(data[p + 2] & 0x80))
	{
		if (((size_t)data[p + 2] << 8 | data[p + 3]) != n)
			return SIMPLEIMG_ERR_BITSTREAM;
		p += 4;
		for (k = 0; k < 4; k++)
		{
			i = 0;
			while (i < n)
			{
				unsigned int c;
				if (p >= size)
					return SIMPLEIMG_ERR_BITSTREAM;
				c = data[p++];
				if (c > 128)
				{
					c -= 128;
					if (p >= size || c > n - i)
						return SIMPLEIMG_ERR_BITSTREAM;
					for (; c; c--)
						dst[4 * i++ + k] = data[p];
					p++;
				}
				else
				{
					if (!c || c > n - i || p + c > size)
						return SIMPLEIMG_ERR_BITSTREAM;
					for (; c; c--)
						dst[4 * i++ + k] = data[p++];
				}
			}
		}
		*pos = p;
		return SIMPLEIMG_OK;
	}
	{
		unsigned int shift = 0;
		i = 0;
		while (i < n)
		{
			if (p + 4 > size)
				return SIMPLEIMG_ERR_BITSTREAM;
			if (data[p] == 1 && data[p + 1] == 1 && data[p + 2] == 1)
			{
				size_t count = (size_t)data[p + 3] << shift;
				if (!i || count > n - i)
					return SIMPLEIMG_ERR_BITSTREAM;
				for (; count; count--, i++)
					memcpy(dst + 4 * i, dst + 4 * (i - 1), 4);
				shift += 8;
			}
			else
			{
				memcpy(dst + 4 * i++, data + p, 4);
				shift = 0;
			}
			p += 4;
		}
	}
	*pos = p;
	return SIMPLEIMG_OK;
}

static unsigned char linear_to_srgb8(double v)
{
	double e;
	if (!(v > 0.0))
		return 0;
	if (v >= 1.0)
		return 255;
	e = v <= 0.0031308 ? 12.92 * v : 1.055 * pow(v, 1.0 / 2.4) - 0.055;
	return (unsigned char)(e * 255.0 + 0.5);
}

/* The header: "#?RADIANCE" (or "#?RGBE"), variable lines up to an empty
 * one, then the resolution string, which says how scanlines map to the
 * picture: "-Y h +X w" is the usual top-to-bottom, left-to-right; the first
 * axis is the scanline order, so "+X w -Y h" stores columns.
 *
 * Shown as an image viewer does at exposure 0, like the OpenEXR filter:
 * linear values clamped to [0, 1], then the sRGB curve. A component m with
 * exponent e is m * 2^(e - 136), as in Greg Ward's rgbe.c and the readers
 * that follow it (ffmpeg, stb_image); Radiance itself adds half a step to m.
 * EXPOSURE lines are ignored. XYZE files are refused. */
static int decode_hdr(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	size_t pos = 0, n1, n2, s, i;
	unsigned long v1 = 0, v2 = 0;
	char a1, a2, s1, s2;
	unsigned int w, h;
	unsigned char *rgb = NULL, *line = NULL;
	int err;

	if (!(size >= 10 && !memcmp(data, "#?RADIANCE", 10)) && !(size >= 6 && !memcmp(data, "#?RGBE", 6)))
		return SIMPLEIMG_ERR_BITSTREAM;
	/* variables, up to the empty line */
	for (;;)
	{
		size_t start = pos;
		while (pos < size && data[pos] != '\n')
			pos++;
		if (pos >= size)
			return SIMPLEIMG_ERR_BITSTREAM;
		if (pos - start >= 7 && !memcmp(data + start, "FORMAT=", 7))
		{
			static const char rgbe[] = "32-bit_rle_rgbe";
			if (pos - start - 7 != sizeof(rgbe) - 1 || memcmp(data + start + 7, rgbe, sizeof(rgbe) - 1))
				return SIMPLEIMG_ERR_VARIANT;
		}
		pos++;
		if (pos - start == 1)
			break;
	}
	/* resolution string: two (sign, axis, count) triples */
	{
		size_t p = pos;
		while (p < size && data[p] == ' ')
			p++;
		if (p + 2 > size)
			return SIMPLEIMG_ERR_BITSTREAM;
		s1 = (char)data[p];
		a1 = (char)data[p + 1];
		p += 2;
		if (pnm_next_int(data, size, &p, &v1) != SIMPLEIMG_OK)
			return SIMPLEIMG_ERR_BITSTREAM;
		while (p < size && data[p] == ' ')
			p++;
		if (p + 2 > size)
			return SIMPLEIMG_ERR_BITSTREAM;
		s2 = (char)data[p];
		a2 = (char)data[p + 1];
		p += 2;
		if (pnm_next_int(data, size, &p, &v2) != SIMPLEIMG_OK)
			return SIMPLEIMG_ERR_BITSTREAM;
		while (p < size && data[p] != '\n')
			p++;
		pos = p + 1;
	}
	if ((s1 != '+' && s1 != '-') || (s2 != '+' && s2 != '-') ||
	    !((a1 == 'Y' && a2 == 'X') || (a1 == 'X' && a2 == 'Y')))
		return SIMPLEIMG_ERR_BITSTREAM;
	n1 = v1;
	n2 = v2;
	w = (unsigned int)(a1 == 'Y' ? v2 : v1);
	h = (unsigned int)(a1 == 'Y' ? v1 : v2);

	err = alloc_rgb(w, h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;
	line = (unsigned char *)malloc(n2 * 4);
	if (!line)
	{
		free(rgb);
		return SIMPLEIMG_ERR_MEMORY;
	}
	for (s = 0; s < n1; s++)
	{
		if ((err = hdr_scanline(data, size, &pos, line, n2)) != SIMPLEIMG_OK)
		{
			free(line);
			free(rgb);
			return err;
		}
		for (i = 0; i < n2; i++)
		{
			size_t x, y;
			const unsigned char *e = line + 4 * i;
			unsigned char *d;
			double f;
			/* "-Y" runs from the top, "+X" from the left */
			if (a1 == 'Y')
			{
				y = s1 == '-' ? s : h - 1 - s;
				x = s2 == '+' ? i : w - 1 - i;
			}
			else
			{
				x = s1 == '+' ? s : w - 1 - s;
				y = s2 == '-' ? i : h - 1 - i;
			}
			d = rgb + (y * w + x) * 3;
			if (!e[3])
			{
				d[0] = d[1] = d[2] = 0;
				continue;
			}
			f = ldexp(1.0, (int)e[3] - 136);
			d[0] = linear_to_srgb8(e[0] * f);
			d[1] = linear_to_srgb8(e[1] * f);
			d[2] = linear_to_srgb8(e[2] * f);
		}
	}
	free(line);
	*out = rgb;
	*width = w;
	*height = h;
	return SIMPLEIMG_OK;
}

/* ------------------------------------------------------------------------- */
/* FITS (Flexible Image Transport System), primary image                     */
/* ------------------------------------------------------------------------- */

/* One header value: the text after "= " in an 80-column card, up to a '/'
 * comment. Numbers only; FITS writes them as Fortran does, so 1.0D3 is read
 * as 1.0E3. */
static int fits_card_number(const unsigned char *card, double *v)
{
	char buf[72];
	size_t i, n = 0;
	char *end;
	if (card[8] != '=' || card[9] != ' ')
		return 0;
	for (i = 10; i < 80 && card[i] != '/'; i++)
		if (card[i] != ' ' && n + 1 < sizeof(buf))
			buf[n++] = (char)(card[i] == 'D' || card[i] == 'd' ? 'E' : card[i]);
	buf[n] = 0;
	if (!n)
		return 0;
	*v = strtod(buf, &end);
	return *end == 0;
}

static int fits_key_is(const unsigned char *card, const char *key)
{
	size_t n = strlen(key), i;
	if (memcmp(card, key, n))
		return 0;
	for (i = n; i < 8; i++)
		if (card[i] != ' ')
			return 0;
	return 1;
}

/* The sample at index i, as a physical value (BZERO + BSCALE * raw), or NaN
 * for BLANK and for floating-point NaN. */
static double fits_sample(const unsigned char *p, int bitpix, size_t i, double bscale, double bzero,
                          int has_blank, long long blank)
{
	long long raw;
	switch (bitpix)
	{
	case 8:
		raw = p[i];
		break;
	case 16:
		raw = (short)(p[2 * i] << 8 | p[2 * i + 1]);
		break;
	case 32:
		raw = (int)be32(p + 4 * i);
		break;
	case 64:
		raw = (long long)((unsigned long long)be32(p + 8 * i) << 32 | be32(p + 8 * i + 4));
		break;
	case -32:
	{
		unsigned long b = be32(p + 4 * i);
		float f;
		unsigned int u = (unsigned int)b;
		memcpy(&f, &u, 4);
		return bzero + bscale * f;
	}
	default: /* -64 */
	{
		unsigned long long b = (unsigned long long)be32(p + 8 * i) << 32 | be32(p + 8 * i + 4);
		double d;
		memcpy(&d, &b, 8);
		return bzero + bscale * d;
	}
	}
	if (has_blank && raw == blank)
		return NAN;
	return bzero + bscale * (double)raw;
}

/* A primary image of 2 dimensions, or 3 where the third is 3 or 4 colour
 * planes (red, green, blue, alpha), the layout ffmpeg reads and writes. FITS
 * stores the bottom row first.
 *
 * FITS samples are measurements, not intensities, so there is no single
 * right rendering. Greyscale images are stretched linearly from the lowest
 * to the highest value - DATAMIN and DATAMAX when the header gives them, the
 * extremes of the data otherwise - which is what ffmpeg does and the default
 * of SAOImage DS9. BLANK and NaN samples are black. Colour planes are taken
 * as they are, 0 to 255 for 8 bits and 0 to 65535 for 16 bits, since that is
 * what a colour FITS file written from a picture holds. Further dimensions
 * (a cube's other planes) are ignored, as are extensions after the primary
 * image. */
static int decode_fits(const unsigned char *data, size_t size,
                       unsigned char **out, unsigned int *width, unsigned int *height)
{
	double bitpix = 0, naxis = -1, n1 = 0, n2 = 0, n3 = 1, bscale = 1, bzero = 0, blank = 0;
	double dmin = 0, dmax = 0, lo, hi, v;
	int has_blank = 0, has_min = 0, has_max = 0, ended = 0, colour, bp;
	size_t pos, w, h, planes, x, y, k, bytes, npx;
	unsigned char *rgb = NULL;
	const unsigned char *px;
	int err;

	if (size < 2880 || memcmp(data, "SIMPLE  =", 9) != 0)
		return SIMPLEIMG_ERR_BITSTREAM;
	for (pos = 0; pos + 80 <= size && !ended; pos += 80)
	{
		const unsigned char *c = data + pos;
		if (fits_key_is(c, "END"))
			ended = 1;
		else if (fits_key_is(c, "BITPIX"))
			fits_card_number(c, &bitpix);
		else if (fits_key_is(c, "NAXIS"))
			fits_card_number(c, &naxis);
		else if (fits_key_is(c, "NAXIS1"))
			fits_card_number(c, &n1);
		else if (fits_key_is(c, "NAXIS2"))
			fits_card_number(c, &n2);
		else if (fits_key_is(c, "NAXIS3"))
			fits_card_number(c, &n3);
		else if (fits_key_is(c, "BSCALE"))
			fits_card_number(c, &bscale);
		else if (fits_key_is(c, "BZERO"))
			fits_card_number(c, &bzero);
		else if (fits_key_is(c, "BLANK"))
			has_blank = fits_card_number(c, &blank);
		else if (fits_key_is(c, "DATAMIN"))
			has_min = fits_card_number(c, &dmin);
		else if (fits_key_is(c, "DATAMAX"))
			has_max = fits_card_number(c, &dmax);
	}
	if (!ended)
		return SIMPLEIMG_ERR_BITSTREAM;
	/* the data starts on the next 2880-byte record */
	pos = (pos + 2879) / 2880 * 2880;
	bp = (int)bitpix;
	if (bp != 8 && bp != 16 && bp != 32 && bp != 64 && bp != -32 && bp != -64)
		return SIMPLEIMG_ERR_BITSTREAM;
	if (naxis < 2)
		return SIMPLEIMG_ERR_VARIANT; /* no image in the primary HDU */
	if (n1 < 1 || n2 < 1 || n1 > 65535 || n2 > 65535 || n3 < 1)
		return SIMPLEIMG_ERR_BITSTREAM;
	w = (size_t)n1;
	h = (size_t)n2;
	colour = naxis == 3 && (n3 == 3 || n3 == 4) && (bp == 8 || bp == 16);
	planes = colour ? 3 : 1;
	bytes = (size_t)(bp < 0 ? -bp : bp) / 8;
	npx = w * h;
	if (pos > size || (size - pos) / bytes / planes < npx)
		return SIMPLEIMG_ERR_BITSTREAM;
	px = data + pos;

	err = alloc_rgb((unsigned int)w, (unsigned int)h, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;

	if (colour)
	{
		double full = bp == 8 ? 255.0 : 65535.0;
		for (k = 0; k < 3; k++)
			for (y = 0; y < h; y++)
				for (x = 0; x < w; x++)
				{
					v = fits_sample(px, bp, k * npx + y * w + x, bscale, bzero, has_blank, (long long)blank);
					v = v != v ? 0 : floor(v * 255.0 / full + 0.5);
					rgb[((h - 1 - y) * w + x) * 3 + k] = (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v);
				}
	}
	else
	{
		if (has_min && has_max && dmax > dmin)
		{
			lo = dmin;
			hi = dmax;
		}
		else
		{
			lo = HUGE_VAL;
			hi = -HUGE_VAL;
			for (k = 0; k < npx; k++)
			{
				v = fits_sample(px, bp, k, bscale, bzero, has_blank, (long long)blank);
				if (v != v || v == HUGE_VAL || v == -HUGE_VAL)
					continue;
				if (v < lo)
					lo = v;
				if (v > hi)
					hi = v;
			}
		}
		for (y = 0; y < h; y++)
			for (x = 0; x < w; x++)
			{
				unsigned char *d = rgb + ((h - 1 - y) * w + x) * 3;
				v = fits_sample(px, bp, y * w + x, bscale, bzero, has_blank, (long long)blank);
				if (v != v || !(hi > lo))
					v = 0; /* BLANK or NaN, or a flat image */
				else
				{
					v = floor((v - lo) * 255.0 / (hi - lo) + 0.5);
					v = v < 0 ? 0 : v > 255 ? 255 : v;
				}
				d[0] = d[1] = d[2] = (unsigned char)v;
			}
	}
	*out = rgb;
	*width = (unsigned int)w;
	*height = (unsigned int)h;
	return SIMPLEIMG_OK;
}

/* ------------------------------------------------------------------------- */
/* DPX (SMPTE ST 268)                                                        */
/* ------------------------------------------------------------------------- */

/* One image element of the file, and how its samples are laid out. The k-th
 * sample of a line is component k % ncomp of pixel k / ncomp. */
typedef struct
{
	const unsigned char *px;
	int be;                       /* byte order of the file */
	unsigned int bits, packing;   /* packing: 0 packed, 1 filled A, 2 filled B */
	unsigned int ncomp;
	int continuous;               /* 10-bit lines that do not start on a word */
	unsigned long long stride;    /* bytes a line, padding included */
	unsigned long long per_line;  /* samples a line */
} DpxElement;

static float dpx_float(unsigned long v)
{
	unsigned int bits = (unsigned int)v;
	float f;
	memcpy(&f, &bits, 4);
	return f;
}

/* Sample k of line y, as a code value: 0 to 2^bits - 1, or the float itself. */
static double dpx_sample(const DpxElement *e, size_t y, size_t k)
{
	const unsigned char *line = e->px + (size_t)(e->stride * y);
	unsigned long w;
	size_t bit;
	unsigned int in, sh;

	switch (e->bits)
	{
	case 8:
		return line[k];
	case 16:
		return e->be ? be16(line + 2 * k) : (unsigned int)(line[2 * k] | (line[2 * k + 1] << 8));
	case 32:
		return dpx_float(rd32(line + 4 * k, e->be));
	case 12:
		if (e->packing)
		{
			unsigned int v = e->be ? be16(line + 2 * k) : (unsigned int)(line[2 * k] | (line[2 * k + 1] << 8));
			return (e->packing == 1 ? v >> 4 : v) & 0xFFF;
		}
		break;
	case 10:
		if (e->packing)
		{
			if (e->continuous)
			{
				unsigned long long at = e->per_line * y + k;
				line = e->px;
				k = (size_t)at;
			}
			/* Three samples a word. The first is the highest one, except in a
			 * one-component element, where it is the lowest: this is how files
			 * are written, and how ffmpeg and OpenImageIO read them. */
			sh = (unsigned int)(k % 3);
			if (e->ncomp > 1)
				sh = 2 - sh;
			return (rd32(line + k / 3 * 4, e->be) >> (sh * 10 + (e->packing == 1 ? 2 : 0))) & 0x3FF;
		}
		break;
	}
	/* packed: a string of bits through 32-bit words, lowest bit first */
	bit = k * e->bits;
	in = (unsigned int)(bit % 32);
	w = rd32(line + bit / 32 * 4, e->be) >> in;
	if (in + e->bits > 32)
		w |= rd32(line + bit / 32 * 4 + 4, e->be) << (32 - in);
	return w & ((1UL << e->bits) - 1);
}

static unsigned char dpx_unit_to_8(double v)
{
	return (unsigned char)(!(v > 0.0) ? 0 : v >= 1.0 ? 255 : v * 255.0 + 0.5);
}

/* The samples are shown as they are stored, printing density and logarithmic
 * ones included, as ffmpeg and OpenImageIO give them: the transfer field of the
 * header is too often wrong to grade a picture from it (ffmpeg writes "linear"
 * whatever it encodes). The exception is floating point marked linear, which
 * gets the sRGB curve, as Radiance HDR does above. */
static int decode_dpx(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	DpxElement e;
	unsigned long offset, w, h, eol, black, white;
	unsigned int orient, elements, desc, transfer, colour, encoding, c, dw, dh;
	unsigned long long line_bytes, aligned, avail, need;
	int yuv = 0, order[3] = {0, 1, 2}, full = 0, linear, err;
	double kr = 0.2126, kb = 0.0722, max, ylo, yrange, crange;
	unsigned char *rgb = NULL;
	size_t x, y;

	if (size < 1408)
		return SIMPLEIMG_ERR_BITSTREAM;
	if (memcmp(data, "SDPX", 4) == 0)
		e.be = 1;
	else if (memcmp(data, "XPDS", 4) == 0)
		e.be = 0;
	else
		return SIMPLEIMG_ERR_BITSTREAM;

#define DPX16(at) (e.be ? be16(data + (at)) : (unsigned int)(data[at] | (data[(at) + 1] << 8)))
	orient = DPX16(768);
	elements = DPX16(770);
	w = rd32(data + 772, e.be);
	h = rd32(data + 776, e.be);
	desc = data[800];
	transfer = data[801];
	colour = data[802];
	e.bits = data[803];
	e.packing = DPX16(804);
	encoding = DPX16(806);
	offset = rd32(data + 808, e.be);
	eol = rd32(data + 812, e.be);
#undef DPX16
	if (offset == 0 || offset == 0xFFFFFFFFUL)
		offset = rd32(data + 4, e.be);
	if (!w || !h || w > 65535 || h > 65535 || offset < 1408 || offset >= size)
		return SIMPLEIMG_ERR_BITSTREAM;
	if (encoding != 0 && encoding != 0xFFFF)
		return SIMPLEIMG_ERR_VARIANT; /* run-length encoded */
	if (e.packing > 2)
		return SIMPLEIMG_ERR_VARIANT;
	if (e.bits != 8 && e.bits != 10 && e.bits != 12 && e.bits != 16 && e.bits != 32)
		return SIMPLEIMG_ERR_VARIANT;

	switch (desc)
	{
	case 1: case 2: case 3:
		/* one of red, green and blue: a colour picture in three elements, of
		 * which showing one alone would be wrong */
		if (elements > 1 && elements != 0xFFFF)
			return SIMPLEIMG_ERR_VARIANT;
		/* fall through */
	case 4: case 6:
		e.ncomp = 1;
		order[1] = order[2] = 0;
		break;
	case 50: /* R G B */
		e.ncomp = 3;
		break;
	case 51: /* R G B A */
		e.ncomp = 4;
		break;
	case 52: /* A B G R */
		e.ncomp = 4;
		order[0] = 3;
		order[1] = 2;
		order[2] = 1;
		break;
	case 100: /* Cb Y Cr Y, two pixels */
		e.ncomp = 2;
		yuv = 1;
		break;
	case 101: /* Cb Y A Cr Y A, two pixels */
	case 102: /* Cb Y Cr */
		e.ncomp = 3;
		yuv = 1;
		break;
	case 103: /* Cb Y Cr A */
		e.ncomp = 4;
		yuv = 1;
		break;
	default:
		return SIMPLEIMG_ERR_VARIANT;
	}
	if (yuv && e.bits == 32)
		return SIMPLEIMG_ERR_VARIANT;

	/* Lines take a whole number of 32-bit words, plus the padding the header
	 * announces. Both are given up when the file is too short for them: some
	 * writers leave neither. */
	e.per_line = (unsigned long long)w * e.ncomp;
	e.continuous = 0;
	if (e.bits == 10 && e.packing)
		line_bytes = (e.per_line + 2) / 3 * 4;
	else if (e.bits == 12 && e.packing)
		line_bytes = e.per_line * 2;
	else if (e.bits == 10 || e.bits == 12)
		line_bytes = (e.per_line * e.bits + 31) / 32 * 4;
	else
		line_bytes = e.per_line * (e.bits / 8);
	aligned = (line_bytes + 3) / 4 * 4;
	avail = size - offset;
	if (e.bits == 10 && e.packing &&
	    ((offset >= 1664 && memcmp(data + 1556, "Scanity", 7) == 0) || memcmp(data + 160, "Lasergraphics Inc.", 18) == 0))
	{
		/* these scanners run the samples on from one line to the next */
		e.continuous = 1;
		e.stride = 0;
		need = (e.per_line * h + 2) / 3 * 4;
	}
	else
	{
		e.stride = aligned;
		if (eol && eol != 0xFFFFFFFFUL && (aligned + eol) * h <= avail)
			e.stride += eol;
		else if (aligned * h > avail)
			e.stride = line_bytes;
		need = e.stride * h;
	}
	if (need > avail)
		return SIMPLEIMG_ERR_BITSTREAM;
	e.px = data + offset;

	max = e.bits == 32 ? 1.0 : (double)((1UL << e.bits) - 1);
	linear = e.bits == 32 && transfer == 2;
	if (yuv)
	{
		/* 601 when the header says so, or says nothing of a picture of that
		 * size; 709 otherwise. Studio levels, unless the television header
		 * gives black at 0 and white at the highest code. */
		if ((colour >= 7 && colour <= 10) || (colour != 5 && colour != 6 && h <= 576))
		{
			kr = 0.299;
			kb = 0.114;
		}
		if (offset >= 1968)
		{
			black = rd32(data + 1952, e.be);
			white = rd32(data + 1964, e.be);
			full = black != 0xFFFFFFFFUL && white != 0xFFFFFFFFUL &&
			       dpx_float(black) == 0.0f && dpx_float(white) == (float)max;
		}
	}
	/* studio levels: 16 to 235 for luma and 16 to 240 for chroma, on 8 bits */
	ylo = full ? 0 : 16.0 * (double)(1UL << (e.bits - 8));
	yrange = full ? max : 219.0 / 16.0 * ylo;
	crange = full ? max : 224.0 / 16.0 * ylo;

	/* orientations 4 to 7 store the columns of the picture as lines */
	dw = (unsigned int)(orient >= 4 && orient <= 7 ? h : w);
	dh = (unsigned int)(orient >= 4 && orient <= 7 ? w : h);
	err = alloc_rgb(dw, dh, &rgb);
	if (err != SIMPLEIMG_OK)
		return err;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			size_t dx = x, dy = y;
			unsigned char *d;
			switch (orient)
			{
			case 1: dx = w - 1 - x; break;
			case 2: dy = h - 1 - y; break;
			case 3: dx = w - 1 - x; dy = h - 1 - y; break;
			case 4: dx = y; dy = x; break;
			case 5: dx = h - 1 - y; dy = x; break;
			case 6: dx = y; dy = w - 1 - x; break;
			case 7: dx = h - 1 - y; dy = w - 1 - x; break;
			}
			d = rgb + (dy * dw + dx) * 3;
			if (yuv)
			{
				double luma, cb, cr, mid = (double)(1UL << (e.bits - 1));
				size_t at = x * e.ncomp;
				luma = (dpx_sample(&e, y, at + 1) - ylo) / yrange;
				if (desc == 100 || desc == 101)
				{
					/* a last column without its pair has no Cr of its own */
					size_t pair = (x & ~(size_t)1) * e.ncomp;
					size_t red = pair + e.ncomp;
					cb = dpx_sample(&e, y, pair);
					if (red >= e.per_line)
						red = pair >= e.ncomp ? pair - e.ncomp : pair;
					cr = red == pair ? mid : dpx_sample(&e, y, red);
				}
				else
				{
					cb = dpx_sample(&e, y, at);
					cr = dpx_sample(&e, y, at + 2);
				}
				cb = (cb - mid) / crange;
				cr = (cr - mid) / crange;
				d[0] = dpx_unit_to_8(luma + 2 * (1 - kr) * cr);
				d[1] = dpx_unit_to_8(luma - (2 * kb * (1 - kb) * cb + 2 * kr * (1 - kr) * cr) / (1 - kr - kb));
				d[2] = dpx_unit_to_8(luma + 2 * (1 - kb) * cb);
				continue;
			}
			for (c = 0; c < 3; c++)
			{
				double v = dpx_sample(&e, y, x * e.ncomp + order[c]);
				d[c] = linear ? linear_to_srgb8(v) : dpx_unit_to_8(v / max);
			}
		}
	*out = rgb;
	*width = dw;
	*height = dh;
	return SIMPLEIMG_OK;
}

/* ------------------------------------------------------------------------- */
/* ICO and CUR (Windows icons and cursors)                                   */
/* ------------------------------------------------------------------------- */

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_FAILURE_STRINGS
#define STBI_MAX_DIMENSIONS 8192
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#include "stb/stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

static unsigned int ico_u16(const unsigned char *p) { return p[0] | p[1] << 8; }
static unsigned int ico_u32(const unsigned char *p) { return ico_u16(p) | ico_u16(p + 2) << 16; }

typedef struct
{
	unsigned int w, h, bits, head; /* head: size of the header, 0 for PNG */
	const unsigned char *data;
	size_t size;
} IcoPicture;

/* What the picture itself says: the directory of a cursor has other things in
 * the place of the depth, and many files are wrong about the size. */
static int ico_look(IcoPicture *p)
{
	static const unsigned char png[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
	const unsigned char *d = p->data;
	if (p->size >= 33 && !memcmp(d, png, 8))
	{
		static const unsigned char channels[7] = {1, 0, 3, 1, 2, 0, 4};
		p->w = (unsigned int)d[16] << 24 | d[17] << 16 | d[18] << 8 | d[19];
		p->h = (unsigned int)d[20] << 24 | d[21] << 16 | d[22] << 8 | d[23];
		p->bits = d[25] < 7 ? d[24] * channels[d[25]] : 0;
		p->head = 0;
		return p->w && p->h && p->w <= 8192 && p->h <= 8192;
	}
	if (p->size < 12)
		return 0;
	p->head = ico_u32(d);
	if (p->head == 12)
	{
		p->w = ico_u16(d + 4);
		p->h = ico_u16(d + 6) / 2;
		p->bits = ico_u16(d + 10);
	}
	else if (p->head >= 40 && p->head <= p->size)
	{
		p->w = ico_u32(d + 4);
		p->h = ico_u32(d + 8);
		if (p->h > 0x7FFFFFFF)
			return 0;
		p->h /= 2; /* with the mask below */
		p->bits = ico_u16(d + 14);
	}
	else
		return 0;
	return p->w && p->h && p->w <= 8192 && p->h <= 8192;
}

static unsigned char on_white(unsigned int c, unsigned int alpha)
{
	return (unsigned char)((c * alpha + 255 * (255 - alpha) + 127) / 255);
}

static int ico_dib(const IcoPicture *p, unsigned char **out)
{
	const unsigned char *d = p->data, *colours = d + p->head, *pixels, *mask;
	const unsigned int entry = p->head == 12 ? 3 : 4, compression = p->head == 12 ? 0 : ico_u32(d + 16);
	const size_t row = ((size_t)p->w * p->bits + 31) / 32 * 4, mask_row = ((size_t)p->w + 31) / 32 * 4;
	size_t used = p->head, left;
	unsigned int count = 0, x, y;
	int has_alpha = 0, rc;

	if (p->bits != 1 && p->bits != 4 && p->bits != 8 && p->bits != 16 && p->bits != 24 && p->bits != 32)
		return SIMPLEIMG_ERR_VARIANT;
	if (compression == 3 && p->bits == 32)
	{
		/* the usual order, said the long way */
		if (p->head == 40)
			used += 12;
		if (p->size < 52 || ico_u32(d + 40) != 0xFF0000 || ico_u32(d + 44) != 0xFF00 || ico_u32(d + 48) != 0xFF)
			return SIMPLEIMG_ERR_VARIANT;
	}
	else if (compression)
		return SIMPLEIMG_ERR_VARIANT;
	if (p->bits <= 8)
	{
		count = p->head == 12 ? 0 : ico_u32(d + 32);
		if (!count || count > 1u << p->bits)
			count = 1u << p->bits;
		used += (size_t)count * entry;
	}
	if (used > p->size || (p->size - used) / row < p->h)
		return SIMPLEIMG_ERR_BITSTREAM;
	pixels = d + used;
	left = p->size - used - row * p->h;
	/* a file may end before the mask */
	mask = left / mask_row >= p->h ? pixels + row * p->h : NULL;

	/* 32 bits without any alpha are an old icon, to which the mask applies */
	if (p->bits == 32)
		for (y = 0; y < p->h && !has_alpha; y++)
			for (x = 0; x < p->w && !has_alpha; x++)
				has_alpha = pixels[y * row + x * 4 + 3];

	rc = alloc_rgb(p->w, p->h, out);
	if (rc)
		return rc;
	for (y = 0; y < p->h; y++)
	{
		const unsigned char *s = pixels + (p->h - 1 - y) * row, *m = mask ? mask + (p->h - 1 - y) * mask_row : NULL;
		unsigned char *t = *out + (size_t)y * p->w * 3;
		for (x = 0; x < p->w; x++, t += 3)
		{
			unsigned int r, g, b, a = 255;
			if (p->bits <= 8)
			{
				const unsigned int per = 8 / p->bits;
				unsigned int i = s[x / per] >> (8 - p->bits * (x % per + 1)) & ((1u << p->bits) - 1);
				if (i >= count)
					i = 0;
				b = colours[i * entry];
				g = colours[i * entry + 1];
				r = colours[i * entry + 2];
			}
			else if (p->bits == 16)
			{
				const unsigned int v = ico_u16(s + x * 2);
				r = (v >> 10 & 31) * 255 / 31;
				g = (v >> 5 & 31) * 255 / 31;
				b = (v & 31) * 255 / 31;
			}
			else
			{
				const unsigned char *q = s + (size_t)x * (p->bits / 8);
				b = q[0];
				g = q[1];
				r = q[2];
				if (has_alpha)
					a = q[3];
			}
			/* (a pixel that inverts the screen shows nothing here) */
			if (!has_alpha && m && m[x / 8] >> (7 - x % 8) & 1)
				a = 0;
			t[0] = on_white(r, a);
			t[1] = on_white(g, a);
			t[2] = on_white(b, a);
		}
	}
	return SIMPLEIMG_OK;
}

static int decode_ico(const unsigned char *data, size_t size,
                      unsigned char **out, unsigned int *width, unsigned int *height)
{
	unsigned int count, i, tried;
	int rc = SIMPLEIMG_ERR_BITSTREAM;
	double below = 1e18;

	if (size < 22 || ico_u16(data) || (ico_u16(data + 2) != 1 && ico_u16(data + 2) != 2))
		return SIMPLEIMG_ERR_BITSTREAM;
	count = ico_u16(data + 4);
	if (count > (size - 6) / 16)
		count = (unsigned int)((size - 6) / 16);
	if (count > 256)
		count = 256;

	/* the largest picture, with the most colours; the next one if it is damaged */
	for (tried = 0; tried < count; tried++)
	{
		IcoPicture best, p;
		double top = -1;
		memset(&best, 0, sizeof(best));
		for (i = 0; i < count; i++)
		{
			const unsigned char *e = data + 6 + 16 * (size_t)i;
			const size_t length = ico_u32(e + 8), offset = ico_u32(e + 12);
			double rank;
			if (offset >= size)
				continue;
			memset(&p, 0, sizeof(p));
			p.data = data + offset;
			/* (some files give a length too short for any picture) */
			p.size = length >= 40 && length < size - offset ? length : size - offset;
			if (!ico_look(&p))
				continue;
			rank = ((double)p.w * p.h * 256 + p.bits) * 256 + (255 - i);
			if (rank > top && rank < below)
			{
				top = rank;
				best = p;
			}
		}
		if (top < 0)
			break;
		below = top;
		if (best.head)
			rc = ico_dib(&best, out);
		else
		{
			int w, h, n;
			unsigned char *rgba = stbi_load_from_memory(best.data, (int)best.size, &w, &h, &n, 4);
			size_t k;
			if (!rgba)
				rc = SIMPLEIMG_ERR_BITSTREAM;
			else
			{
				rc = alloc_rgb((unsigned int)w, (unsigned int)h, out);
				for (k = 0; !rc && k < (size_t)w * h; k++)
				{
					(*out)[k * 3] = on_white(rgba[k * 4], rgba[k * 4 + 3]);
					(*out)[k * 3 + 1] = on_white(rgba[k * 4 + 1], rgba[k * 4 + 3]);
					(*out)[k * 3 + 2] = on_white(rgba[k * 4 + 2], rgba[k * 4 + 3]);
				}
				best.w = (unsigned int)w;
				best.h = (unsigned int)h;
				stbi_image_free(rgba);
			}
		}
		if (rc == SIMPLEIMG_OK || rc == SIMPLEIMG_ERR_MEMORY)
		{
			*width = best.w;
			*height = best.h;
			return rc;
		}
	}
	return rc;
}

/* ------------------------------------------------------------------------- */

int simpleimg_decode(SimpleImgFormat format, const unsigned char *data, size_t size,
                     unsigned char **out, unsigned int *width, unsigned int *height)
{
	if (!data || !out || !width || !height)
		return SIMPLEIMG_ERR_BITSTREAM;

	switch (format)
	{
	case SIMPLEIMG_PCX:
		return decode_pcx(data, size, out, width, height);
	case SIMPLEIMG_TGA:
		return decode_tga(data, size, out, width, height);
	case SIMPLEIMG_SGI:
		return decode_sgi(data, size, out, width, height);
	case SIMPLEIMG_PNM:
		return decode_pnm(data, size, out, width, height);
	case SIMPLEIMG_XBM:
		return decode_xbm(data, size, out, width, height);
	case SIMPLEIMG_XPM:
		return decode_xpm(data, size, out, width, height);
	case SIMPLEIMG_XWD:
		return decode_xwd(data, size, out, width, height);
	case SIMPLEIMG_SUN:
		return decode_sun(data, size, out, width, height);
	case SIMPLEIMG_WBMP:
		return decode_wbmp(data, size, out, width, height);
	case SIMPLEIMG_HDR:
		return decode_hdr(data, size, out, width, height);
	case SIMPLEIMG_FITS:
		return decode_fits(data, size, out, width, height);
	case SIMPLEIMG_DPX:
		return decode_dpx(data, size, out, width, height);
	case SIMPLEIMG_ICO:
		return decode_ico(data, size, out, width, height);
	}
	return SIMPLEIMG_ERR_VARIANT;
}
