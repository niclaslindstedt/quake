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
// sys_sdl.c -- SDL2 system driver (macOS, Linux), derived from sys_linux.c

#include <unistd.h>
#include <signal.h>
#include <stdlib.h>
#include <limits.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

#include <SDL.h>

#include "quakedef.h"

qboolean	isDedicated;

int		nostdout = 0;

char	*basedir = ".";

cvar_t	sys_linerefresh = {"sys_linerefresh","0"};

// =======================================================================
// General routines
// =======================================================================

void Sys_DebugNumber(int y, int val)
{
}

void Sys_Printf (char *fmt, ...)
{
	va_list		argptr;
	char		text[4096];
	unsigned char	*p;

	va_start (argptr,fmt);
	vsnprintf (text, sizeof(text), fmt, argptr);
	va_end (argptr);

	if (nostdout)
		return;

	for (p = (unsigned char *)text; *p; p++)
	{
		*p &= 0x7f;
		if ((*p > 128 || *p < 32) && *p != 10 && *p != 13 && *p != 9)
			printf("[%02x]", *p);
		else
			putc(*p, stdout);
	}
	fflush(stdout);
}

void Sys_Quit (void)
{
	Host_Shutdown();
	fcntl (0, F_SETFL, fcntl (0, F_GETFL, 0) & ~O_NONBLOCK);
	fflush(stdout);
	SDL_Quit();
	exit(0);
}

void Sys_Init(void)
{
}

void Sys_Error (char *error, ...)
{
	va_list		argptr;
	char		string[1024];
	static int	inerror;

	fcntl (0, F_SETFL, fcntl (0, F_GETFL, 0) & ~O_NONBLOCK);

	va_start (argptr,error);
	vsnprintf (string, sizeof(string), error, argptr);
	va_end (argptr);
	fprintf(stderr, "Error: %s\n", string);

	if (!inerror)
	{
		inerror = 1;
		SDL_ShowSimpleMessageBox (SDL_MESSAGEBOX_ERROR, "Quake Error", string, NULL);
		Host_Shutdown ();
	}
	SDL_Quit();
	exit (1);
}

void Sys_Warn (char *warning, ...)
{
	va_list		argptr;
	char		string[1024];

	va_start (argptr,warning);
	vsnprintf (string, sizeof(string), warning, argptr);
	va_end (argptr);
	fprintf(stderr, "Warning: %s", string);
}

/*
============
Sys_FileTime

returns -1 if not present
============
*/
int	Sys_FileTime (char *path)
{
	struct	stat	buf;

	if (stat (path,&buf) == -1)
		return -1;

	return buf.st_mtime;
}

void Sys_mkdir (char *path)
{
	mkdir (path, 0777);
}

int Sys_FileOpenRead (char *path, int *handle)
{
	int	h;
	struct stat	fileinfo;

	h = open (path, O_RDONLY, 0666);
	*handle = h;
	if (h == -1)
		return -1;

	if (fstat (h,&fileinfo) == -1)
		Sys_Error ("Error fstating %s", path);

	return fileinfo.st_size;
}

int Sys_FileOpenWrite (char *path)
{
	int	handle;

	umask (0);

	handle = open(path,O_RDWR | O_CREAT | O_TRUNC, 0666);

	if (handle == -1)
		Sys_Error ("Error opening %s: %s", path,strerror(errno));

	return handle;
}

int Sys_FileWrite (int handle, void *src, int count)
{
	return write (handle, src, count);
}

void Sys_FileClose (int handle)
{
	close (handle);
}

void Sys_FileSeek (int handle, int position)
{
	lseek (handle, position, SEEK_SET);
}

int Sys_FileRead (int handle, void *dest, int count)
{
	return read (handle, dest, count);
}

void Sys_DebugLog(char *file, char *fmt, ...)
{
	va_list argptr;
	static char data[1024];
	int fd;

	va_start(argptr, fmt);
	vsnprintf(data, sizeof(data), fmt, argptr);
	va_end(argptr);
	fd = open(file, O_WRONLY | O_CREAT | O_APPEND, 0666);
	write(fd, data, strlen(data));
	close(fd);
}

void Sys_EditFile(char *filename)
{
}

double Sys_FloatTime (void)
{
	static Uint64	base;
	static double	freq;
	Uint64			now;

	now = SDL_GetPerformanceCounter ();
	if (!base)
	{
		base = now;
		freq = (double)SDL_GetPerformanceFrequency ();
	}
	return (double)(now - base) / freq;
}

void Sys_LineRefresh(void)
{
}

char *Sys_ConsoleInput(void)
{
	static char text[256];
	int		len;
	fd_set	fdset;
	struct timeval timeout;

	if (cls.state == ca_dedicated)
	{
		FD_ZERO(&fdset);
		FD_SET(0, &fdset); // stdin
		timeout.tv_sec = 0;
		timeout.tv_usec = 0;
		if (select (1, &fdset, NULL, NULL, &timeout) == -1 || !FD_ISSET(0, &fdset))
			return NULL;

		len = read (0, text, sizeof(text));
		if (len < 1)
			return NULL;
		text[len-1] = 0;	// rip off the /n and terminate

		return text;
	}
	return NULL;
}

void Sys_HighFPPrecision (void)
{
}

void Sys_LowFPPrecision (void)
{
}

/*
================
Sys_MakeCodeWriteable

Only needed for the self-modifying x86 assembly, which isn't used here.
================
*/
void Sys_MakeCodeWriteable (unsigned long startaddr, unsigned long length)
{
}

int main (int c, char **v)
{
	double		time, oldtime, newtime;
	quakeparms_t parms;
	extern int vcrFile;
	extern int recording;
	int j;
	qboolean	agentstep;

	signal(SIGFPE, SIG_IGN);

	memset(&parms, 0, sizeof(parms));

	COM_InitArgv(c, v);
	parms.argc = com_argc;
	parms.argv = com_argv;

	// the original 8 MB is too tight for many maps; use 64 MB by default
	parms.memsize = 64*1024*1024;

	j = COM_CheckParm("-mem");
	if (j && j + 1 < com_argc)
		parms.memsize = (int) (Q_atof(com_argv[j+1]) * 1024 * 1024);
	parms.membase = malloc (parms.memsize);
	if (!parms.membase)
		Sys_Error ("Not enough memory free; check disk space\n");

	j = COM_CheckParm("-basedir");
	if (j && j + 1 < com_argc)
		basedir = com_argv[j+1];
	parms.basedir = basedir;

	if (COM_CheckParm("-nostdout"))
		nostdout = 1;

	if (SDL_Init (SDL_INIT_TIMER | SDL_INIT_EVENTS) < 0)
		Sys_Error ("SDL_Init failed: %s", SDL_GetError());

	fcntl(0, F_SETFL, fcntl (0, F_GETFL, 0) | O_NONBLOCK);

	printf ("Quake -- SDL2 port of the id Software GPL release (WinQuake %4.2f)\n", (float)VERSION);

	Host_Init(&parms);

	Sys_Init();

	// -agentstep (agent tooling, not original): every pass of this loop is one
	// accepted host frame on a fake clock (1/72 s plus a margin, so Host_FilterTime
	// never rejects a call). The wall clock then no longer decides how many times
	// Host_Frame runs between two accepted frames, which makes a run repeat; it
	// runs as fast as the machine allows. Combine with host_framerate 0.0138889.
	agentstep = COM_CheckParm("-agentstep") != 0;

	oldtime = Sys_FloatTime () - 0.1;
	while (1)
	{
		if (agentstep)
		{
			Host_Frame (1.0/72.0 + 1e-6);
			continue;
		}

// find time spent rendering last frame
		newtime = Sys_FloatTime ();
		time = newtime - oldtime;

		if (cls.state == ca_dedicated)
		{	// play vcrfiles at max speed
			if (time < sys_ticrate.value && (vcrFile == -1 || recording) )
			{
				SDL_Delay(1);
				continue;	// not time to run a server only tic yet
			}
			time = sys_ticrate.value;
		}

		if (time > sys_ticrate.value*2)
			oldtime = newtime;
		else
			oldtime += time;

		Host_Frame (time);

		// Host_Frame caps the frame rate at 72 fps; don't spin the CPU
		// while waiting for the next frame (timedemos run flat out)
		if (!cls.timedemo)
			SDL_Delay(1);
	}
}
