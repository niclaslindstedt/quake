// sdl_audio.h -- shared SDL_mixer device used by both sound effects and music
#ifndef SDL_AUDIO_H
#define SDL_AUDIO_H
qboolean SDLAudio_Acquire (void);	// opens the mixer on first use
void SDLAudio_Release (void);		// closes it on last release
#endif
