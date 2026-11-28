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
// cd_sdl.c -- "CD audio" played from <gamedir>/music/trackNN.ogg (or .mp3,
// .flac, .wav) through SDL_mixer, standing in for cd_linux.c.

#include <unistd.h>
#include <SDL.h>
#include <SDL_mixer.h>

#include "quakedef.h"
#include "sdl_audio.h"

extern char	com_gamedir[MAX_OSPATH];

static qboolean	cd_initialized;
static qboolean	cd_enabled = true;
static qboolean	cd_playing;
static qboolean	cd_paused;
static qboolean	cd_looping;
static byte		cd_track;
static float	cd_volume = -1;
static Mix_Music	*cd_music;

static Mix_Music *CD_LoadTrack (int track)
{
	static const char	*exts[] = { "ogg", "mp3", "flac", "wav", NULL };
	const char	*dirs[2];
	char		path[MAX_OSPATH * 2];
	int			d, e;
	Mix_Music	*m;

	dirs[0] = com_gamedir;
	dirs[1] = va ("%s/%s", host_parms.basedir, GAMENAME);
	for (d = 0 ; d < 2 ; d++)
	{
		for (e = 0 ; exts[e] ; e++)
		{
			snprintf (path, sizeof(path), "%s/music/track%02i.%s", dirs[d], track, exts[e]);
			if (access (path, R_OK) != 0)
				continue;
			m = Mix_LoadMUS (path);
			if (m)
				return m;
			Con_DPrintf ("CDAudio: couldn't load %s: %s\n", path, Mix_GetError ());
		}
	}
	return NULL;
}

void CDAudio_Stop (void)
{
	if (!cd_initialized)
		return;
	Mix_HaltMusic ();
	if (cd_music)
	{
		Mix_FreeMusic (cd_music);
		cd_music = NULL;
	}
	cd_playing = false;
	cd_paused = false;
}

void CDAudio_Play (byte track, qboolean looping)
{
	if (!cd_initialized || !cd_enabled)
		return;

	if (cd_playing && cd_track == track && cd_looping == looping)
		return;

	CDAudio_Stop ();

	cd_music = CD_LoadTrack (track);
	if (!cd_music)
	{
		Con_DPrintf ("CDAudio: no music for track %i\n", track);
		return;
	}
	if (Mix_PlayMusic (cd_music, looping ? -1 : 0) < 0)
	{
		Con_Printf ("CDAudio: %s\n", Mix_GetError ());
		Mix_FreeMusic (cd_music);
		cd_music = NULL;
		return;
	}
	cd_track = track;
	cd_looping = looping;
	cd_playing = true;
	cd_paused = false;
	Mix_VolumeMusic ((int)(bgmvolume.value * MIX_MAX_VOLUME));
}

void CDAudio_Pause (void)
{
	if (!cd_initialized || !cd_playing || cd_paused)
		return;
	Mix_PauseMusic ();
	cd_paused = true;
}

void CDAudio_Resume (void)
{
	if (!cd_initialized || !cd_playing || !cd_paused)
		return;
	Mix_ResumeMusic ();
	cd_paused = false;
}

static void CD_f (void)
{
	char	*command;

	if (Cmd_Argc () < 2)
	{
		Con_Printf ("cd <on|off|play N|loop N|stop|pause|resume|info>\n");
		return;
	}

	command = Cmd_Argv (1);

	if (!Q_strcasecmp (command, "on"))
		cd_enabled = true;
	else if (!Q_strcasecmp (command, "off"))
	{
		CDAudio_Stop ();
		cd_enabled = false;
	}
	else if (!Q_strcasecmp (command, "play"))
		CDAudio_Play ((byte)Q_atoi (Cmd_Argv (2)), false);
	else if (!Q_strcasecmp (command, "loop"))
		CDAudio_Play ((byte)Q_atoi (Cmd_Argv (2)), true);
	else if (!Q_strcasecmp (command, "stop"))
		CDAudio_Stop ();
	else if (!Q_strcasecmp (command, "pause"))
		CDAudio_Pause ();
	else if (!Q_strcasecmp (command, "resume"))
		CDAudio_Resume ();
	else if (!Q_strcasecmp (command, "info"))
	{
		if (cd_playing)
			Con_Printf ("%s track %i%s\n", cd_paused ? "Paused" : "Playing", cd_track, cd_looping ? " (looping)" : "");
		else
			Con_Printf ("Not playing\n");
		Con_Printf ("Volume is %f\n", bgmvolume.value);
	}
}

void CDAudio_Update (void)
{
	if (!cd_initialized)
		return;

	if (bgmvolume.value != cd_volume)
	{
		cd_volume = bgmvolume.value;
		if (cd_volume < 0) cd_volume = 0;
		if (cd_volume > 1) cd_volume = 1;
		Mix_VolumeMusic ((int)(cd_volume * MIX_MAX_VOLUME));
	}

	if (cd_playing && !cd_paused && !Mix_PlayingMusic ())
		cd_playing = false;	// non-looping track finished
}

int CDAudio_Init (void)
{
	if (cls.state == ca_dedicated)
		return -1;
	if (COM_CheckParm ("-nocdaudio"))
		return -1;
	if (!SDLAudio_Acquire ())
		return -1;

	cd_initialized = true;
	Cmd_AddCommand ("cd", CD_f);
	Con_Printf ("CD Audio Initialized (music files)\n");
	return 0;
}

void CDAudio_Shutdown (void)
{
	if (!cd_initialized)
		return;
	CDAudio_Stop ();
	cd_initialized = false;
	SDLAudio_Release ();
}
