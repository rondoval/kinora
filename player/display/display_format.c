/* SPDX-License-Identifier: MPL-2.0 */
/*
 * display_format.c - the pixel formats a picture can be shown in, known to
 * videocodec.library as VCF_* and to Picasso96 as RGBFTYPE, and the one to
 * ask a decoder for.
 */
#include <graphics/modeid.h>
#include <proto/Picasso96.h>
#include <proto/videocodec.h>

#include "display_private.h"
#include "array_count.h"

/* A pixel format the converter writes and Picasso96 shows */
struct pixel_format
{
	RGBFTYPE p96; /* Picasso96's name */
	ULONG format; /* VCF_* */
	ULONG bytes;  /* of a pixel; all bytes 0 is black in each */
};

static const struct pixel_format pixel_formats[] = {
    {RGBFB_R5G6B5PC, VCF_RGB16, 2}, {RGBFB_B8G8R8A8, VCF_BGRA32, 4}, {RGBFB_R8G8B8A8, VCF_RGBA32, 4},
    {RGBFB_R8G8B8, VCF_RGB24, 3},   {RGBFB_B8G8R8, VCF_BGR24, 3},
    /* the same bytes, the fourth not written: what a converter without an alpha makes (the Pi 5's on a BCM2712 C0).
       After the two above, so a converter that writes both is asked for the one with the alpha */
    {RGBFB_B8G8R8A8, VCF_BGRX32, 4}, {RGBFB_R8G8B8A8, VCF_RGBX32, 4},
};

/**
 * format_from_p96() - The picture format that is a Picasso96 pixel format.
 * @p96: the RGBFTYPE
 *
 * Return: VCF_*, the first of the table for one with two; VCF_Unknown for one the converter does not write.
 */
static ULONG format_from_p96(RGBFTYPE p96)
{
	for (ULONG i = 0; i < ARRAY_COUNT(pixel_formats); i++)
		if (pixel_formats[i].p96 == p96)
			return pixel_formats[i].format;
	return VCF_Unknown;
}

/**
 * format_to_p96() - Picasso96's name for a picture format.
 * @format: VCF_*
 *
 * Return: the RGBFTYPE, RGBFB_NONE for one Picasso96 does not show.
 */
RGBFTYPE format_to_p96(ULONG format)
{
	for (ULONG i = 0; i < ARRAY_COUNT(pixel_formats); i++)
		if (pixel_formats[i].format == format)
			return pixel_formats[i].p96;
	return RGBFB_NONE;
}

/**
 * display_format_bytes() - The bytes of a pixel in a picture format.
 * @format: VCF_*
 *
 * Return: the bytes, 0 for a format not in pixel_formats[].
 */
ULONG display_format_bytes(ULONG format)
{
	for (ULONG i = 0; i < ARRAY_COUNT(pixel_formats); i++)
		if (pixel_formats[i].format == format)
			return pixel_formats[i].bytes;
	return 0;
}

/**
 * display_mode_usable() - Whether the full screen can be in a screen mode.
 * @mode: the mode's display ID
 *
 * Return: TRUE for a Picasso96 mode whose pixel format the converter writes;
 * FALSE for any other, and for one that does not exist (any more).
 */
BOOL display_mode_usable(ULONG mode)
{
	return mode != (ULONG)INVALID_ID && p96GetModeIDAttr(mode, P96IDA_ISP96) &&
	       format_from_p96((RGBFTYPE)p96GetModeIDAttr(mode, P96IDA_RGBFORMAT)) != VCF_Unknown;
}

/**
 * format_pick() - The best of pixel_formats[] that a mask holds, for a screen.
 * @mask:  VCF_MASK()s of the formats a session can write
 * @p96:   the screen's own format
 * @exact: only a format that is the screen's own will do
 *
 * Return: the first that is the screen's own when the mask holds one; else, unless @exact, the first the mask holds; else VCF_Unknown.
 */
static ULONG format_pick(ULONG mask, RGBFTYPE p96, BOOL exact)
{
	for (ULONG i = 0; i < ARRAY_COUNT(pixel_formats); i++)
		if (pixel_formats[i].p96 == p96 && (mask & VCF_MASK(pixel_formats[i].format)) != 0)
			return pixel_formats[i].format;
	for (ULONG i = 0; !exact && i < ARRAY_COUNT(pixel_formats); i++)
		if ((mask & VCF_MASK(pixel_formats[i].format)) != 0)
			return pixel_formats[i].format;
	return VCF_Unknown;
}

/**
 * row_format() - The format to ask one decoder row for.
 * @row:    the row
 * @wanted: the bitmap's own format
 * @exact:  only a format that is the bitmap's own will do
 *
 * Return: the bitmap's own when the decoder or the converter behind it writes it; else, unless @exact, one the
 * decoder writes itself before one the converter adds; VCF_Unknown for none.
 */
static ULONG row_format(const struct VCCodecInfo *row, RGBFTYPE wanted, BOOL exact)
{
	ULONG chained = VC_HAS_FIELD(row->Size, struct VCCodecInfo, ChainOutputFormats) ? row->ChainOutputFormats : 0;
	ULONG any = format_pick(row->OutputFormats | chained, wanted, exact);
	ULONG own = format_pick(row->OutputFormats, wanted, exact);
	if (any != VCF_Unknown && format_to_p96(any) == wanted)
		return any;
	return own != VCF_Unknown ? own : any;
}

/**
 * display_choose_format() - Choose the pixel format to ask a decoder session for.
 * @display: the place
 * @codec:   VCC_*: the stream's codec
 *
 * The bitmap's own format when the decoder or the converter behind it writes
 * it.  A window's box also takes another, which Picasso96 converts as it
 * copies: one the decoder writes itself before one the converter adds.  A
 * screen's bitmap takes its own only.
 *
 * Return: VCF_*, VCF_Unknown when no backend decodes the codec to a format that can be shown there.
 */
ULONG display_choose_format(const struct display *display, ULONG codec)
{
	BOOL exact = display->place.screen != NULL;
	struct BitMap *bitmap = exact ? display->place.screen->RastPort.BitMap : display->place.window->RPort->BitMap;
	RGBFTYPE wanted = (RGBFTYPE)p96GetBitMapAttr(bitmap, P96BMA_RGBFORMAT);
	struct VCCodecInfo row = {.Size = sizeof(row)};
	for (ULONG index = 0; VC_QueryCodec(index, &row) == 0; index++, row.Size = sizeof(row))
	{
		if (row.Codec != codec || row.Kind != VCK_Decoder || (row.Flags & VCCF_Session) == 0)
			continue;
		ULONG format = row_format(&row, wanted, exact);
		if (format != VCF_Unknown)
			return format;
	}
	return VCF_Unknown;
}
