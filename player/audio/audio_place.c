/* SPDX-License-Identifier: MPL-2.0 */
/*
 * audio_place.c - a decoder's channels put where AHI's 7.1 sample frames have
 * them: the two libraries order them differently, and a stream may have fewer.
 */
#include <libraries/audiocodec.h>

#include "audio_out.h"

/* audiocodec.library's channels in the order of AHI's 7.1 sample frame: FL FR RL RR SL SR C LFE */
static const ULONG surround_order[AUDIO_SURROUND_CHANNELS] = {
    ACCH_FrontLeft, ACCH_FrontRight, ACCH_BackLeft, ACCH_BackRight, ACCH_SideLeft, ACCH_SideRight, ACCH_FrontCenter, ACCH_LFE,
};

/**
 * audio_out_placement() - Work out where AHI's 7.1 channels are in a decoder's sample frame.
 * @layout:    ACCH_*: the decoder's channels, in the order of their bits
 * @placement: gets the placement for audio_out_place(); a channel the stream lacks is silent, one AHI has no place for is dropped
 */
void audio_out_placement(ULONG layout, struct audio_placement *placement)
{
	placement->layout = layout;
	placement->channels = 0;
	for (ULONG i = 0; i < AUDIO_SURROUND_CHANNELS; i++)
		placement->source[i] = -1;
	for (ULONG bit = 1; bit != 0; bit <<= 1)
	{
		if ((layout & bit) == 0)
			continue;
		for (ULONG i = 0; i < AUDIO_SURROUND_CHANNELS; i++)
			if (surround_order[i] == bit)
				placement->source[i] = (BYTE)placement->channels;
		placement->channels++;
	}
}

/**
 * audio_out_place() - Put decoded 32-bit sample frames into AHI's 7.1 sample frames.
 * @samples:   the decoder's sample frames (ACF_S32)
 * @frames:    how many
 * @placement: where AHI's channels are in them, worked out for their layout
 * @placed:    gets @frames sample frames of eight
 */
void audio_out_place(const LONG *samples, ULONG frames, const struct audio_placement *placement, LONG *placed)
{
	for (ULONG frame = 0; frame < frames; frame++, samples += placement->channels, placed += AUDIO_SURROUND_CHANNELS)
		for (ULONG i = 0; i < AUDIO_SURROUND_CHANNELS; i++)
			placed[i] = placement->source[i] >= 0 ? samples[placement->source[i]] : 0;
}
