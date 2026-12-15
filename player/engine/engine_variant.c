/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_variant.c - which variant of an HLS film the engine plays (architecture 6.6).
 *
 * The address of an HLS film often answers with a master playlist: the same film in several
 * variants, each with a picture size, a bandwidth and codecs of its own.  demuxer.library plays
 * one of them and lets its caller choose: it calls the hook the engine gives it
 * (DMXA_VariantHook) with what the master says about each.
 *
 * The engine takes the best picture this machine can show: the highest bandwidth among the
 * variants that the codec libraries decode and the full screen holds.  A larger picture would
 * cost more to decode, only to be scaled down, so it comes in question when no other is left,
 * and then the smallest does.  A variant with sound alone is better than no film at all.
 *
 * What is decoded the codec libraries say in their tables (VC_QueryCodec(), AC_QueryCodec()).
 * But a master can leave out a variant's codecs, or give a wrong size.  So the decoder may still
 * refuse the variant chosen; the engine then notes that (variant_refuse()) and opens the address
 * again, and the hook passes over that variant.
 *
 * The hook runs in the reader's process, while it opens the film; the rest of this file in the
 * engine's task, before that or after.
 */
#include <proto/exec.h>
#include <proto/videocodec.h>
#include <proto/audiocodec.h>

#include "engine_private.h"

#define USUAL_DEPTH 8u /* bits a sample, where a master or an older videocodec.library does not say: nearly all video */

/* How well a variant suits this machine, the worst first */
enum suitability
{
	SUITS_NOT,        /* refused by the decoder before, or no library here decodes it */
	SUITS_SOUND_ONLY, /* decoded, but without a picture */
	SUITS_TOO_LARGE,  /* decoded, but larger than the full screen */
	SUITS_WELL,       /* decoded, and the full screen holds it */
};

/**
 * row_takes() - Whether a row of videocodec.library's codec table decodes a variant's pictures.
 * @row:     the row
 * @variant: the variant, its video codec known
 *
 * A row's size is its largest 16:9 picture.  It takes other shapes too, as long as they have no more pixels and
 * neither side is longer than the row's longer one.
 *
 * Return: TRUE when it does; a size the master does not give counts as one it takes.
 */
static BOOL row_takes(const struct VCCodecInfo *row, const struct DMXVariant *variant)
{
	ULONG depth = variant->VideoDepth != 0 ? variant->VideoDepth : USUAL_DEPTH;
	ULONG row_depth = VC_HAS_FIELD(row->Size, struct VCCodecInfo, BitDepth) ? row->BitDepth : USUAL_DEPTH;
	if (row->Codec != variant->VideoCodec || row->Kind != VCK_Decoder || (row->Flags & VCCF_Session) == 0 || row_depth != depth)
		return FALSE;
	ULONG longest = row->MaxWidth > row->MaxHeight ? row->MaxWidth : row->MaxHeight;
	return variant->Width <= longest && variant->Height <= longest &&
	       variant->Width * variant->Height <= row->MaxWidth * row->MaxHeight;
}

/**
 * video_decoded() - Whether videocodec.library decodes a variant's video.
 * @variant: the variant
 *
 * Return: TRUE when it does, when the variant has none, or when the master does not name the codec: the decoder will
 * tell.
 */
static BOOL video_decoded(const struct DMXVariant *variant)
{
	if (variant->VideoCodec == DMXV_Unknown || variant->VideoCodec == VCC_None)
		return TRUE;
	struct VCCodecInfo row = {.Size = sizeof(row)};
	for (ULONG index = 0; VC_QueryCodec(index, &row) == 0; index++, row.Size = sizeof(row))
		if (row_takes(&row, variant))
			return TRUE;
	return FALSE;
}

/**
 * audio_decoded() - Whether audiocodec.library decodes a variant's sound.
 * @variant: the variant
 *
 * Return: TRUE when it does, when the variant has none, or when the master does not name the codec.
 */
static BOOL audio_decoded(const struct DMXVariant *variant)
{
	if (variant->AudioCodec == DMXV_Unknown || variant->AudioCodec == ACC_None)
		return TRUE;
	struct ACCodecInfo row = {.Size = sizeof(row)};
	for (ULONG index = 0; AC_QueryCodec(index, &row) == 0; index++, row.Size = sizeof(row))
		if (row.Codec == variant->AudioCodec)
			return TRUE;
	return FALSE;
}

/**
 * refused() - Whether the video decoder refused a variant since the film was asked for.
 * @engine: the engine
 * @index:  the variant, from 0 in the master's order
 *
 * Return: TRUE when it did.
 */
static BOOL refused(const struct engine *engine, ULONG index)
{
	for (ULONG i = 0; i < engine->variants_refused_count; i++)
		if (engine->variants_refused[i] == index)
			return TRUE;
	return FALSE;
}

/**
 * variant_suitability() - How well a variant suits this machine.
 * @engine:  the engine
 * @variant: the variant, not refused before
 *
 * Return: SUITS_*.
 */
static enum suitability variant_suitability(const struct engine *engine, const struct DMXVariant *variant)
{
	/* a codec without a number here (DMXV_Other) is in no table, so neither of these finds it */
	if (!video_decoded(variant) || !audio_decoded(variant))
		return SUITS_NOT;
	if (variant->VideoCodec == VCC_None && variant->Width == 0)
		return SUITS_SOUND_ONLY;
	BOOL screen_holds = variant->Width <= engine->screen_width && variant->Height <= engine->screen_height;
	return screen_holds || engine->screen_width == 0 ? SUITS_WELL : SUITS_TOO_LARGE;
}

/**
 * better() - Whether a variant is a better choice than the best one so far.
 * @variant:    the variant
 * @suits:      how it suits
 * @best:       the best so far, NULL for none
 * @best_suits: how that suits
 *
 * Return: TRUE when it suits better.  Of two that suit alike, the higher bandwidth is better, as it stands for
 * quality; but where the picture is too large or cannot be decoded the lower is, as it stands for the smaller picture.
 */
static BOOL better(const struct DMXVariant *variant, enum suitability suits, const struct DMXVariant *best,
                   enum suitability best_suits)
{
	if (best == NULL)
		return TRUE;
	if (suits != best_suits)
		return suits > best_suits;
	BOOL more_is_better = suits == SUITS_WELL || suits == SUITS_SOUND_ONLY;
	return more_is_better ? variant->Bandwidth > best->Bandwidth : variant->Bandwidth < best->Bandwidth;
}

/**
 * variant_choose() - The hook demuxer.library calls to choose a variant (DMXA_VariantHook).
 * @hook:    the hook, its h_Data the engine
 * @object:  NULL
 * @message: the variants
 *
 * Return: the index of the best one not refused before.  When none suits, that is still one: its decoder then says
 * what is wrong, and the user reads it.
 */
static ULONG variant_choose(struct Hook *hook asm("a0"), APTR object asm("a2"), struct DMXVariantMessage *message asm("a1"))
{
	(void)object;
	const struct engine *engine = hook->h_Data;
	const struct DMXVariant *best = NULL;
	enum suitability best_suits = SUITS_NOT;
	ULONG best_index = 0;
	for (ULONG index = 0; index < message->Count; index++)
	{
		if (refused(engine, index))
			continue;
		const struct DMXVariant *variant = message->Variants[index];
		enum suitability suits = variant_suitability(engine, variant);
		if (better(variant, suits, best, best_suits))
		{
			best = variant;
			best_suits = suits;
			best_index = index;
		}
	}
	return best_index;
}

/**
 * variant_setup() - Make the hook the reader opens a film with.
 * @engine: the engine
 */
void variant_setup(struct engine *engine)
{
	engine->variant_hook = (struct Hook){.h_Entry = (HOOKFUNC)(APTR)variant_choose, .h_Data = engine};
}

/**
 * variant_forget() - Forget the variants refused: another film is asked for.
 * @engine: the engine
 */
void variant_forget(struct engine *engine)
{
	engine->variants_refused_count = 0;
}

/**
 * variant_refuse() - The video decoder refused the film: note its variant, so that the next open takes another.
 * @engine: the engine, the film open (engine->file_info filled)
 *
 * Return: TRUE when opening the film again can help.  FALSE when it is no HLS master, when no variant is left, or
 * after ENGINE_VARIANTS_REFUSED of them.
 */
BOOL variant_refuse(struct engine *engine)
{
	ULONG count = engine->variants_refused_count;
	ULONG variant = engine->file_info.Variant;
	if (count + 1 >= engine->file_info.Variants || count >= ENGINE_VARIANTS_REFUSED || refused(engine, variant))
		return FALSE;
	engine->variants_refused[engine->variants_refused_count++] = variant;
	return TRUE;
}
