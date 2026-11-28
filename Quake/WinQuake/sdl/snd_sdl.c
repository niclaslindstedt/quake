/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
// snd_sdl.c -- SDL2 replacement for snd_linux.c.
//
// Quake mixes into a circular "DMA" buffer and asks the driver where the
// hardware read position is.  Here the hardware is an SDL_mixer post-mix
// hook: it consumes the ring buffer and adds it on top of the music that
// SDL_mixer is playing (see cd_sdl.c), advancing the read position.

#include <SDL.h>
#include <SDL_mixer.h>

#include "quakedef.h"
#include "sdl_audio.h"

#define SND_SAMPLES	32768		// mono samples in ring buffer, power of two

static int		snd_inited;
static int		audio_refs;
static short	*snd_buffer;

qboolean SDLAudio_Acquire (void)
{
	if (audio_refs == 0)
	{
		if (SDL_InitSubSystem (SDL_INIT_AUDIO) < 0)
		{
			Con_Printf ("SDL audio init failed: %s\n", SDL_GetError ());
			return false;
		}
		Mix_Init (MIX_INIT_OGG | MIX_INIT_MP3 | MIX_INIT_FLAC);
		if (Mix_OpenAudioDevice (44100, AUDIO_S16SYS, 2, 1024, NULL, 0) < 0)
		{
			Con_Printf ("Mix_OpenAudio failed: %s\n", Mix_GetError ());
			SDL_QuitSubSystem (SDL_INIT_AUDIO);
			return false;
		}
	}
	audio_refs++;
	return true;
}

void SDLAudio_Release (void)
{
	if (audio_refs <= 0)
		return;
	if (--audio_refs == 0)
	{
		Mix_CloseAudio ();
		Mix_Quit ();
		SDL_QuitSubSystem (SDL_INIT_AUDIO);
	}
}

static void SNDDMA_PostMix (void *udata, Uint8 *stream, int len)
{
	short	*out = (short *)stream;
	int		count = len / 2;	// 16-bit samples, interleaved stereo
	int		pos, i, v;

	if (!snd_inited || !shm)
		return;

	pos = shm->samplepos;
	for (i = 0 ; i < count ; i++)
	{
		v = out[i] + snd_buffer[pos];
		if (v > 32767) v = 32767;
		else if (v < -32768) v = -32768;
		out[i] = v;
		pos = (pos + 1) & (SND_SAMPLES - 1);
	}
	shm->samplepos = pos;
}

qboolean SNDDMA_Init (void)
{
	int		freq, channels;
	Uint16	format;

	snd_inited = 0;

	if (!SDLAudio_Acquire ())
		return false;

	Mix_QuerySpec (&freq, &format, &channels);

	snd_buffer = calloc (SND_SAMPLES, sizeof(short));
	if (!snd_buffer)
	{
		SDLAudio_Release ();
		return false;
	}

	shm = &sn;
	shm->splitbuffer = 0;
	shm->samplebits = 16;
	shm->speed = freq;
	shm->channels = 2;
	shm->samples = SND_SAMPLES;
	shm->samplepos = 0;
	shm->submission_chunk = 1;
	shm->soundalive = true;
	shm->gamealive = true;
	shm->buffer = (unsigned char *)snd_buffer;

	snd_inited = 1;
	Mix_SetPostMix (SNDDMA_PostMix, NULL);
	return true;
}

int SNDDMA_GetDMAPos (void)
{
	if (!snd_inited)
		return 0;
	return shm->samplepos;
}

void SNDDMA_Shutdown (void)
{
	if (snd_inited)
	{
		Mix_SetPostMix (NULL, NULL);
		snd_inited = 0;
		SDLAudio_Release ();
		free (snd_buffer);
		snd_buffer = NULL;
	}
}

void SNDDMA_Submit (void)
{
}
