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
// vid_sdl.c -- SDL2 video + input driver for the software renderer,
// replacing vid_x.c.  The engine renders into an 8-bit buffer exactly as it
// did on X11/DOS; each frame is expanded through the palette into a 32-bit
// texture that SDL scales to the window.

#include <SDL.h>

#include "quakedef.h"
#ifndef GLQUAKE
#include "d_local.h"
#endif


viddef_t	vid;				// global video state
unsigned short	d_8to16table[256];
unsigned	d_8to24table[256];

cvar_t	_windowed_mouse = {"_windowed_mouse","1", true};
cvar_t	m_filter = {"m_filter","0", true};
cvar_t	vid_mode = {"vid_mode","0", false};

static float	mouse_x, mouse_y;
static float	old_mouse_x, old_mouse_y;
static qboolean	mouse_avail;
static qboolean	mouse_grabbed;
static qboolean	window_focused = true;


static SDL_Window	*sdl_window;
static qboolean		vid_fullscreen;
int		vid_surfcachesize;
void	*vid_surfcache;
static int	vid_highhunkmark;

static SDL_Renderer	*sdl_renderer;
static SDL_Texture	*sdl_texture;
static byte			*vid_framebuffer;
Uint32			vid_palette32[256];	// also used by sdl/agent.c
double			vid_present_ms;		// time spent in the last VID_Update


/*
================
VID_AllocBuffers

z-buffer and surface cache come off the high hunk, like vid_x.c did
================
*/
static void VID_AllocBuffers (void)
{
	int		zsize;
	byte	*mem;

	if (d_pzbuffer)
	{
		D_FlushCaches ();
		Hunk_FreeToHighMark (vid_highhunkmark);
		d_pzbuffer = NULL;
	}
	vid_highhunkmark = Hunk_HighMark ();

	zsize = vid.width * vid.height * sizeof (*d_pzbuffer);
	vid_surfcachesize = D_SurfaceCacheForRes (vid.width, vid.height);

	mem = Hunk_HighAllocName (zsize + vid_surfcachesize, "video");
	if (!mem)
		Sys_Error ("Not enough memory for video mode\n");

	d_pzbuffer = (short *)mem;
	vid_surfcache = mem + zsize;
	D_InitCaches (vid_surfcache, vid_surfcachesize);
}

static int VID_ParmValue (char *parm, int def)
{
	int i = COM_CheckParm (parm);
	if (i && i + 1 < com_argc)
		return Q_atoi (com_argv[i+1]);
	return def;
}

void VID_SetPalette (unsigned char *palette)
{
	int i;

	for (i = 0 ; i < 256 ; i++)
	{
		vid_palette32[i] = 0xff000000u | (palette[i*3] << 16) | (palette[i*3+1] << 8) | palette[i*3+2];
		d_8to24table[i] = (palette[i*3+2] << 16) | (palette[i*3+1] << 8) | palette[i*3];
	}
}

void VID_ShiftPalette (unsigned char *palette)
{
	VID_SetPalette (palette);
}

void VID_Init (unsigned char *palette)
{
	int			width, height, scale, flags;
	SDL_Rect	bounds;

	if (SDL_InitSubSystem (SDL_INIT_VIDEO) < 0)
		Sys_Error ("VID: SDL video init failed: %s", SDL_GetError ());

	Cvar_RegisterVariable (&vid_mode);

	width = VID_ParmValue ("-width", 640);
	height = VID_ParmValue ("-height", width * 3 / 4);
	if (COM_CheckParm ("-winsize"))
	{
		int i = COM_CheckParm ("-winsize");
		if (i + 2 < com_argc)
		{
			width = Q_atoi (com_argv[i+1]);
			height = Q_atoi (com_argv[i+2]);
		}
	}
	width &= ~7;
	if (width < 320) width = 320;
	if (height < 200) height = 200;
	if (width > MAXWIDTH) width = MAXWIDTH;
	if (height > MAXHEIGHT) height = MAXHEIGHT;

	vid.width = vid.conwidth = width;
	vid.height = vid.conheight = height;
	vid.maxwarpwidth = WARP_WIDTH;
	vid.maxwarpheight = WARP_HEIGHT;
	vid.numpages = 1;
	vid.colormap = host_colormap;
	vid.fullbright = 256 - LittleLong (*((int *)vid.colormap + 2048));
	vid.aspect = ((float)vid.height / (float)vid.width) * (320.0 / 240.0);

	vid_framebuffer = malloc (width * height);
	if (!vid_framebuffer)
		Sys_Error ("VID: out of memory");
	memset (vid_framebuffer, 0, width * height);

	vid.buffer = vid.conbuffer = vid_framebuffer;
	vid.rowbytes = vid.conrowbytes = width;
	vid.direct = NULL;

	// pick an integer window scale that fits comfortably on the desktop
	scale = VID_ParmValue ("-scale", 0);
	if (scale <= 0)
	{
		scale = 1;
		if (SDL_GetDisplayUsableBounds (0, &bounds) == 0)
		{
			while (width * (scale + 1) <= bounds.w * 0.9 && height * (scale + 1) <= bounds.h * 0.9)
				scale++;
		}
	}

	vid_fullscreen = COM_CheckParm ("-fullscreen") != 0;
	flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
	if (COM_CheckParm ("-hidden"))		// automation: render without showing a window
		flags |= SDL_WINDOW_HIDDEN;
	if (vid_fullscreen)
		flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;

	SDL_SetHint (SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
	// only the OpenGL render driver honours vsync off on macOS (metal and
	// software present at display refresh); Host_FilterTime paces frames at 72.
	// It is only a hint: where there is no GL (e.g. SDL_VIDEODRIVER=dummy or
	// offscreen without EGL) SDL_CreateRenderer falls back to another driver.
	SDL_SetHint (SDL_HINT_RENDER_DRIVER, "opengl");
	SDL_SetHint (SDL_HINT_RENDER_VSYNC, "0");
	SDL_SetHint (SDL_HINT_MOUSE_RELATIVE_MODE_WARP, "0");

	sdl_window = SDL_CreateWindow ("Quake", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
			width * scale, height * scale, flags);
	if (!sdl_window)
		Sys_Error ("VID: couldn't create window: %s", SDL_GetError ());

	sdl_renderer = SDL_CreateRenderer (sdl_window, -1, SDL_RENDERER_ACCELERATED);
	if (!sdl_renderer)
		sdl_renderer = SDL_CreateRenderer (sdl_window, -1, 0);
	if (!sdl_renderer)
		Sys_Error ("VID: couldn't create renderer: %s", SDL_GetError ());

	{
		SDL_RendererInfo	info;
		if (SDL_GetRendererInfo (sdl_renderer, &info) == 0)
			Con_Printf ("VID: SDL video driver %s, renderer %s\n",
					SDL_GetCurrentVideoDriver (), info.name);
	}

	SDL_RenderSetVSync (sdl_renderer, 0);
	SDL_RenderSetLogicalSize (sdl_renderer, width, height);

	sdl_texture = SDL_CreateTexture (sdl_renderer, SDL_PIXELFORMAT_ARGB8888,
			SDL_TEXTUREACCESS_STREAMING, width, height);
	if (!sdl_texture)
		Sys_Error ("VID: couldn't create texture: %s", SDL_GetError ());

	VID_SetPalette (palette);
	VID_AllocBuffers ();

	SDL_SetRenderDrawColor (sdl_renderer, 0, 0, 0, 255);
	SDL_RenderClear (sdl_renderer);
	SDL_RenderPresent (sdl_renderer);
}

void VID_Shutdown (void)
{
	if (sdl_window)
	{
		SDL_SetRelativeMouseMode (SDL_FALSE);
		if (sdl_texture) SDL_DestroyTexture (sdl_texture);
		if (sdl_renderer) SDL_DestroyRenderer (sdl_renderer);
		SDL_DestroyWindow (sdl_window);
		sdl_window = NULL;
	}
	SDL_QuitSubSystem (SDL_INIT_VIDEO);
}

/*
================
VID_Update

The whole 8-bit buffer is always converted; it's cheap and keeps the
SDL texture in sync no matter which rects the engine flagged as dirty.
================
*/
void VID_Update (vrect_t *rects)
{
	void	*pixels;
	int		pitch, x, y;
	byte	*src;
	Uint32	*dst;

	double	t0;

	if (!sdl_texture)
		return;

	t0 = Sys_DoubleTime ();

	if (SDL_LockTexture (sdl_texture, NULL, &pixels, &pitch) == 0)
	{
		src = vid.buffer;
		for (y = 0 ; y < vid.height ; y++)
		{
			dst = (Uint32 *)((byte *)pixels + y * pitch);
			for (x = 0 ; x < vid.width ; x++)
				dst[x] = vid_palette32[src[x]];
			src += vid.rowbytes;
		}
		SDL_UnlockTexture (sdl_texture);
	}

	SDL_RenderClear (sdl_renderer);
	SDL_RenderCopy (sdl_renderer, sdl_texture, NULL, NULL);
	SDL_RenderPresent (sdl_renderer);
	vid_present_ms = (Sys_DoubleTime () - t0) * 1000.0;
}

int VID_SetMode (int modenum, unsigned char *palette)
{
	return true;
}

void VID_HandlePause (qboolean pause)
{
}

void D_BeginDirectRect (int x, int y, byte *pbitmap, int width, int height)
{
}

void D_EndDirectRect (int x, int y, int width, int height)
{
}


static void VID_ToggleFullscreen (void)
{
	vid_fullscreen = !vid_fullscreen;
	SDL_SetWindowFullscreen (sdl_window, vid_fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
}

/*
=============================================================================

INPUT

=============================================================================
*/

static int MapKey (SDL_Keycode sym)
{
	switch (sym)
	{
	case SDLK_PAGEUP:		return K_PGUP;
	case SDLK_PAGEDOWN:		return K_PGDN;
	case SDLK_HOME:			return K_HOME;
	case SDLK_END:			return K_END;
	case SDLK_LEFT:			return K_LEFTARROW;
	case SDLK_RIGHT:		return K_RIGHTARROW;
	case SDLK_DOWN:			return K_DOWNARROW;
	case SDLK_UP:			return K_UPARROW;
	case SDLK_ESCAPE:		return K_ESCAPE;
	case SDLK_RETURN:
	case SDLK_KP_ENTER:		return K_ENTER;
	case SDLK_TAB:			return K_TAB;
	case SDLK_F1:			return K_F1;
	case SDLK_F2:			return K_F2;
	case SDLK_F3:			return K_F3;
	case SDLK_F4:			return K_F4;
	case SDLK_F5:			return K_F5;
	case SDLK_F6:			return K_F6;
	case SDLK_F7:			return K_F7;
	case SDLK_F8:			return K_F8;
	case SDLK_F9:			return K_F9;
	case SDLK_F10:			return K_F10;
	case SDLK_F11:			return K_F11;
	case SDLK_F12:			return K_F12;
	case SDLK_BACKSPACE:	return K_BACKSPACE;
	case SDLK_DELETE:		return K_DEL;
	case SDLK_INSERT:		return K_INS;
	case SDLK_PAUSE:		return K_PAUSE;
	case SDLK_LSHIFT:
	case SDLK_RSHIFT:		return K_SHIFT;
	case SDLK_LCTRL:
	case SDLK_RCTRL:		return K_CTRL;
	case SDLK_LALT:
	case SDLK_RALT:			return K_ALT;
	case SDLK_KP_DIVIDE:	return '/';
	case SDLK_KP_MULTIPLY:	return '*';
	case SDLK_KP_MINUS:		return '-';
	case SDLK_KP_PLUS:		return '+';
	case SDLK_KP_PERIOD:	return K_DEL;
	case SDLK_KP_0:			return K_INS;
	case SDLK_KP_1:			return K_END;
	case SDLK_KP_2:			return K_DOWNARROW;
	case SDLK_KP_3:			return K_PGDN;
	case SDLK_KP_4:			return K_LEFTARROW;
	case SDLK_KP_5:			return '5';
	case SDLK_KP_6:			return K_RIGHTARROW;
	case SDLK_KP_7:			return K_HOME;
	case SDLK_KP_8:			return K_UPARROW;
	case SDLK_KP_9:			return K_PGUP;
	default:
		break;
	}

	if (sym >= 32 && sym < 127)
	{
		if (sym >= 'A' && sym <= 'Z')
			sym = sym - 'A' + 'a';
		return sym;
	}
	return 0;
}

static void IN_UpdateGrab (void)
{
	qboolean want;

	want = mouse_avail && window_focused &&
		(vid_fullscreen || _windowed_mouse.value) &&
		key_dest == key_game;

	if (want != mouse_grabbed)
	{
		SDL_SetRelativeMouseMode (want ? SDL_TRUE : SDL_FALSE);
		mouse_grabbed = want;
		mouse_x = mouse_y = 0;
	}
}

void Sys_SendKeyEvents (void)
{
	SDL_Event	ev;
	int			key;

	if (!sdl_window)
		return;

	while (SDL_PollEvent (&ev))
	{
		switch (ev.type)
		{
		case SDL_QUIT:
			Sys_Quit ();
			break;

		case SDL_WINDOWEVENT:
			if (ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
				window_focused = true;
			else if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
				window_focused = false;
			break;

		case SDL_KEYDOWN:
		case SDL_KEYUP:
			// Alt+Enter / Cmd+Enter toggles fullscreen, Cmd+Q (GUI+Q) quits
			if (ev.type == SDL_KEYDOWN && !ev.key.repeat &&
				ev.key.keysym.sym == SDLK_RETURN && (ev.key.keysym.mod & (KMOD_ALT | KMOD_GUI)))
			{
				VID_ToggleFullscreen ();
				break;
			}
			if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_q && (ev.key.keysym.mod & KMOD_GUI))
			{
				Sys_Quit ();
				break;
			}
			key = MapKey (ev.key.keysym.sym);
			if (key)
				Key_Event (key, ev.type == SDL_KEYDOWN);
			break;

		case SDL_MOUSEMOTION:
			if (mouse_grabbed)
			{
				mouse_x += ev.motion.xrel;
				mouse_y += ev.motion.yrel;
			}
			break;

		case SDL_MOUSEBUTTONDOWN:
		case SDL_MOUSEBUTTONUP:
			if (!mouse_avail)
				break;
			switch (ev.button.button)
			{
			case SDL_BUTTON_LEFT:	key = K_MOUSE1; break;
			case SDL_BUTTON_RIGHT:	key = K_MOUSE2; break;
			case SDL_BUTTON_MIDDLE:	key = K_MOUSE3; break;
			default:				key = 0; break;
			}
			if (key)
				Key_Event (key, ev.type == SDL_MOUSEBUTTONDOWN);
			break;

		case SDL_MOUSEWHEEL:
			if (ev.wheel.y > 0)
			{
				Key_Event (K_MWHEELUP, true);
				Key_Event (K_MWHEELUP, false);
			}
			else if (ev.wheel.y < 0)
			{
				Key_Event (K_MWHEELDOWN, true);
				Key_Event (K_MWHEELDOWN, false);
			}
			break;
		}
	}

	IN_UpdateGrab ();
}

void IN_Init (void)
{

	Cvar_RegisterVariable (&_windowed_mouse);
	Cvar_RegisterVariable (&m_filter);
	if (COM_CheckParm ("-nomouse"))
		return;
	mouse_x = mouse_y = 0.0;
	mouse_avail = 1;
}

void IN_Shutdown (void)
{
	SDL_SetRelativeMouseMode (SDL_FALSE);
	mouse_avail = 0;
}

void IN_Commands (void)
{
	IN_UpdateGrab ();
}

void IN_Move (usercmd_t *cmd)
{
	if (!mouse_avail || !mouse_grabbed)
		return;

	if (m_filter.value)
	{
		float mx = mouse_x, my = mouse_y;
		mouse_x = (mx + old_mouse_x) * 0.5;
		mouse_y = (my + old_mouse_y) * 0.5;
		old_mouse_x = mx;
		old_mouse_y = my;
	}
	else
	{
		old_mouse_x = mouse_x;
		old_mouse_y = mouse_y;
	}

	mouse_x *= sensitivity.value;
	mouse_y *= sensitivity.value;

	if ( (in_strafe.state & 1) || (lookstrafe.value && (in_mlook.state & 1) ))
		cmd->sidemove += m_side.value * mouse_x;
	else
		cl.viewangles[YAW] -= m_yaw.value * mouse_x;
	if (in_mlook.state & 1)
		V_StopPitchDrift ();

	if ( (in_mlook.state & 1) && !(in_strafe.state & 1))
	{
		cl.viewangles[PITCH] += m_pitch.value * mouse_y;
		if (cl.viewangles[PITCH] > 80)
			cl.viewangles[PITCH] = 80;
		if (cl.viewangles[PITCH] < -70)
			cl.viewangles[PITCH] = -70;
	}
	else
	{
		if ((in_strafe.state & 1) && noclip_anglehack)
			cmd->upmove -= m_forward.value * mouse_y;
		else
			cmd->forwardmove -= m_forward.value * mouse_y;
	}
	mouse_x = mouse_y = 0.0;
}

// QuakeWorld's renderer brackets its drawing with these (vid_win.c locks a DirectDraw surface);
// the 8-bit buffer here is always ours, as in vid_x.c.
void VID_LockBuffer (void)
{
}

void VID_UnlockBuffer (void)
{
}
