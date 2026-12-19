/*
agent.c -- automation / debug commands for driving the game from scripts
(SDL port addition, NOT part of id's Quake).

Commands
  setpos x y z [pitch yaw roll]   teleport the local player (needs a local server)
  getpos                          print "setpos ..." for the current position
  agent_when_ready <cmds>         run <cmds> once fully in game, console retracted,
                                  + agent_settle frames
  agent_sleep <frames> <cmds>     run <cmds> after <frames> presented frames
  agent_capture <file.png> [state.json]
                                  save the next frame (native resolution, PNG),
                                  and the state JSON of that same frame
  agent_bench <frames> <file>     measure frames, write JSON stats (+ state)
  agent_info [file]               print / write JSON with current state
  agent_quit                      exit immediately (no config.cfg write, no menu)
  agent_ents <file> [prefix]      write every live server edict (classname prefix
                                  filter optional) as JSON
  agent_at <seconds> <cmds>       run <cmds> once the server's game time (sv.time)
                                  reaches <seconds>

Quote multi-command text: agent_sleep 10 "god; impulse 7"

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.
*/

#include <SDL.h>
#include <zlib.h>

#include "quakedef.h"
#ifndef GLQUAKE
#include "r_local.h"
#endif

extern Uint32	vid_palette32[256];
extern double	vid_present_ms;
extern int		r_framecount;
#ifdef GLQUAKE
// The GL renderer keeps none of the software renderer's counters: they read 0 here, and the
// render time is not measured (the bench's render_ms is 0).
extern mleaf_t	*r_viewleaf;
static int		c_surf, r_drawnpolycount, d_spanpixcount, c_faceclip, r_polycount;
static int		r_amodels_drawn, r_outofsurfaces, r_outofedges, r_cnumsurfs;
static double	r_time1;
#else
extern int		c_surf;
extern int		r_drawnpolycount;
extern int		d_spanpixcount;
#endif
extern cvar_t	scr_fov;
extern cvar_t	scr_viewsize;
extern cvar_t	skill;

cvar_t	agent_settle = {"agent_settle", "10"};

// GE timing addition: MAP-LOAD STAGES. Agent_LoadStage marks the end of a stage of a map's load
// (calls in sv_main.c, model.c and cl_parse.c, each marked "GE timing addition"); a stage met more
// than once (the brush models load as the world does) adds up. The first frame drawn in the map
// closes the load, and with agent_loadtimes 1 the stages are printed then, in the order first met,
// as "load: <stage> <ms> ms <count>x", and "load: total <ms> ms" (printing nothing before, so the
// printing costs no stage). The server's sv.start begins a load; on a client with no local server
// (a demo) cl.serverinfo begins it. Reads the clock only: the game is unchanged.
cvar_t	agent_loadtimes = {"agent_loadtimes", "0"};
#define MAX_LOAD_STAGES	32
static double	load_start, load_last;
static qboolean	load_on;
static int		load_count;
static struct { char name[16]; double ms; int times; } load_stages[MAX_LOAD_STAGES];

void Agent_LoadStage (char *stage)
{
	double	now = Sys_FloatTime ();
	int		i;

	if (!strcmp (stage, "sv.start") || (!load_on && !strcmp (stage, "cl.serverinfo")))
	{
		load_start = load_last = now;
		load_on = true;
		load_count = 0;
	}
	if (!load_on)
		return;
	for (i = 0; i < load_count; i++)
		if (!strcmp (load_stages[i].name, stage))
			break;
	if (i == load_count && load_count < MAX_LOAD_STAGES)
	{
		Q_strncpy (load_stages[i].name, stage, sizeof(load_stages[i].name) - 1);
		load_stages[i].name[sizeof(load_stages[i].name) - 1] = 0;
		load_stages[i].ms = 0;
		load_stages[i].times = 0;
		load_count++;
	}
	if (i < load_count)
	{
		load_stages[i].ms += (now - load_last) * 1000.0;
		load_stages[i].times++;
	}
	load_last = now;
	if (!strcmp (stage, "frame.first"))
	{
		load_on = false;
		if (!agent_loadtimes.value)
			return;
		for (i = 0; i < load_count; i++)
			Con_Printf ("load: %-14s %8.2f ms %dx\n", load_stages[i].name, load_stages[i].ms,
				load_stages[i].times);
		Con_Printf ("load: total          %8.2f ms\n", (now - load_start) * 1000.0);
	}
}

#define MAX_PENDING	64

typedef struct
{
	int		frames;			// frames left; -1 = waiting for "ready"
	int		settle;			// frames counted while ready
	char	text[1024];
} pending_t;

static pending_t	pending[MAX_PENDING];
static int			numpending;

#define MAX_TIMED	32

typedef struct
{
	double	time;			// server time (sv.time) to fire at
	char	text[1024];
} timed_t;

static timed_t		timed[MAX_TIMED];
static int			numtimed;

static char		capture_path[MAX_OSPATH];
static char		capture_state[MAX_OSPATH];	// "" = no state file
static qboolean	capture_requested;

typedef struct
{
	int		frames_left, frames_total;
	char	path[MAX_OSPATH];
	double	last_time;
	double	frame_ms_sum, frame_ms_min, frame_ms_max;
	double	render_ms_sum, render_ms_min, render_ms_max;
	double	present_ms_sum;
	int		samples, frame_samples;
	int		last_framecount, last_csurf;
	double	faceclip, polys, drawnpolys, amodels, visedicts, surfcache_builds;
	double	outofsurfs, outofedges;
	int		max_drawnpolys, max_polys;
	int		frames_3d;
} bench_t;

static bench_t	bench;
static int		last_framecount;

/*
=============================================================================
helpers
=============================================================================
*/

// text after the first <skip> tokens of the command line, unquoted if it is
// a single quoted string
static char *Agent_ArgsAfter (int skip)
{
	static char	buf[1024];
	char		*s = Cmd_Args ();
	int			i, len;

	if (!s)
		return "";
	for (i = 0 ; i < skip ; i++)
	{
		while (*s == ' ' || *s == '\t') s++;
		if (*s == '"')
		{
			s++;
			while (*s && *s != '"') s++;
			if (*s) s++;
		}
		else
			while (*s && *s != ' ' && *s != '\t') s++;
	}
	while (*s == ' ' || *s == '\t') s++;
	Q_strncpy (buf, s, sizeof(buf) - 1);
	buf[sizeof(buf) - 1] = 0;
	len = strlen (buf);
	while (len > 0 && (buf[len-1] == ' ' || buf[len-1] == '\n' || buf[len-1] == '\r'))
		buf[--len] = 0;
	if (len >= 2 && buf[0] == '"' && buf[len-1] == '"')
	{
		buf[len-1] = 0;
		return buf + 1;
	}
	return buf;
}

static void Agent_Queue (int frames, char *text)
{
	if (numpending == MAX_PENDING)
	{
		Con_Printf ("agent: too many pending commands\n");
		return;
	}
	pending[numpending].frames = frames;
	pending[numpending].settle = 0;
	Q_strncpy (pending[numpending].text, text, sizeof(pending[0].text) - 1);
	pending[numpending].text[sizeof(pending[0].text) - 1] = 0;
	numpending++;
}

static qboolean Agent_InGame (void)
{
	return cls.state == ca_connected && cls.signon == SIGNONS && cl.worldmodel != NULL;
}

// in game, and the console has finished sliding away (unless it was opened)
static qboolean Agent_Ready (void)
{
	extern float scr_con_current;
	return Agent_InGame () && (scr_con_current <= 0 || key_dest == key_console);
}

static char *Agent_WeaponName (int it)
{
	switch (it)
	{
	case IT_AXE:				return "axe";
	case IT_SHOTGUN:			return "shotgun";
	case IT_SUPER_SHOTGUN:		return "supershotgun";
	case IT_NAILGUN:			return "nailgun";
	case IT_SUPER_NAILGUN:		return "supernailgun";
	case IT_GRENADE_LAUNCHER:	return "grenadelauncher";
	case IT_ROCKET_LAUNCHER:	return "rocketlauncher";
	case IT_LIGHTNING:			return "lightning";
	default:					return "none";
	}
}

static void Agent_GetPosition (vec3_t origin, vec3_t angles)
{
	float *src = NULL;
	int i;

	if (sv.active && svs.clients[0].active && svs.clients[0].edict)
		src = svs.clients[0].edict->v.origin;
	else if (cl.viewentity > 0 && cl.viewentity < MAX_EDICTS)
		src = cl_entities[cl.viewentity].origin;
	for (i = 0 ; i < 3 ; i++)
	{
		origin[i] = src ? src[i] : 0;
		angles[i] = cl.viewangles[i];
	}
}

static void Agent_WriteJSONString (FILE *f, char *s)
{
	fputc ('"', f);
	for ( ; s && *s ; s++)
	{
		unsigned char c = *s & 0x7f;
		if (c == '"' || c == '\\') fprintf (f, "\\%c", c);
		else if (c == '\n') fputs ("\\n", f);
		else if (c < 32) fprintf (f, "\\u%04x", c);
		else fputc (c, f);
	}
	fputc ('"', f);
}

static void Agent_WriteState (FILE *f)
{
	vec3_t	origin, angles;
	int		leafnum = -1, contents = 0;

	Agent_GetPosition (origin, angles);
	if (cl.worldmodel && r_viewleaf)
	{
		leafnum = r_viewleaf - cl.worldmodel->leafs;
		contents = r_viewleaf->contents;
	}

	fprintf (f, "  \"state\": {\n");
	fprintf (f, "    \"game\": \"quake\",\n");
	fprintf (f, "    \"map\": ");
	Agent_WriteJSONString (f, cl.worldmodel ? cl.worldmodel->name : "");
	fprintf (f, ",\n    \"levelname\": ");
	Agent_WriteJSONString (f, cl.levelname);
	fprintf (f, ",\n    \"in_game\": %s,\n", Agent_InGame () ? "true" : "false");
	fprintf (f, "    \"origin\": [%.3f, %.3f, %.3f],\n", origin[0], origin[1], origin[2]);
	fprintf (f, "    \"eye\": [%.3f, %.3f, %.3f],\n", r_refdef.vieworg[0], r_refdef.vieworg[1], r_refdef.vieworg[2]);
	fprintf (f, "    \"angles\": [%.3f, %.3f, %.3f],\n", angles[0], angles[1], angles[2]);
	fprintf (f, "    \"setpos\": \"setpos %.1f %.1f %.1f %.1f %.1f %.1f\",\n",
		origin[0], origin[1], origin[2], angles[0], angles[1], angles[2]);
	fprintf (f, "    \"weapon\": \"%s\",\n", Agent_WeaponName (cl.stats[STAT_ACTIVEWEAPON]));
	fprintf (f, "    \"health\": %d,\n", cl.stats[STAT_HEALTH]);
	fprintf (f, "    \"armor\": %d,\n", cl.stats[STAT_ARMOR]);
	fprintf (f, "    \"ammo\": {\"current\": %d, \"shells\": %d, \"nails\": %d, \"rockets\": %d, \"cells\": %d},\n",
		cl.stats[STAT_AMMO], cl.stats[STAT_SHELLS], cl.stats[STAT_NAILS], cl.stats[STAT_ROCKETS], cl.stats[STAT_CELLS]);
	fprintf (f, "    \"items\": %d,\n", cl.items);
	fprintf (f, "    \"monsters\": [%d, %d],\n", cl.stats[STAT_MONSTERS], cl.stats[STAT_TOTALMONSTERS]);
	fprintf (f, "    \"secrets\": [%d, %d],\n", cl.stats[STAT_SECRETS], cl.stats[STAT_TOTALSECRETS]);
	fprintf (f, "    \"skill\": %d,\n", (int)skill.value);
	fprintf (f, "    \"time\": %.3f,\n", cl.time);
	fprintf (f, "    \"realtime\": %.17g,\n", realtime);	/* the host clock GLQuake scrolls its sky and ripples its water on */
	if (sv.active)
		fprintf (f, "    \"sv_time\": %.17g,\n", sv.time);
	else
		fprintf (f, "    \"sv_time\": null,\n");
	fprintf (f, "    \"paused\": %s,\n", cl.paused ? "true" : "false");
	fprintf (f, "    \"view_leaf\": %d,\n", leafnum);
	fprintf (f, "    \"view_contents\": %d,\n", contents);
	fprintf (f, "    \"resolution\": [%d, %d],\n", vid.width, vid.height);
	fprintf (f, "    \"refdef\": [%d, %d, %d, %d],\n", r_refdef.vrect.x, r_refdef.vrect.y, r_refdef.vrect.width, r_refdef.vrect.height);
	fprintf (f, "    \"fov\": %.1f,\n", scr_fov.value);
	fprintf (f, "    \"viewsize\": %.0f,\n", scr_viewsize.value);
#ifdef GLQUAKE
	fprintf (f, "    \"renderer\": \"gl\"\n");
#else
	fprintf (f, "    \"renderer\": \"software\"\n");
#endif
	fprintf (f, "  }");
}

/*
=============================================================================
PNG writer (8-bit buffer through the palette, native resolution)
=============================================================================
*/

static void PNG_Chunk (FILE *f, const char *type, const byte *data, unsigned len)
{
	byte	hdr[8];
	uLong	crc;

	hdr[0] = len >> 24; hdr[1] = len >> 16; hdr[2] = len >> 8; hdr[3] = len;
	memcpy (hdr + 4, type, 4);
	fwrite (hdr, 1, 8, f);
	if (len)
		fwrite (data, 1, len, f);
	crc = crc32 (0, (const Bytef *)type, 4);
	if (len)
		crc = crc32 (crc, data, len);
	hdr[0] = crc >> 24; hdr[1] = crc >> 16; hdr[2] = crc >> 8; hdr[3] = crc;
	fwrite (hdr, 1, 4, f);
}

static qboolean Agent_WritePNG (char *path)
{
	static const byte sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
	int		w = vid.width, h = vid.height, x, y;
	uLongf	zlen;
	byte	*raw, *z, *p, ihdr[13];
	Uint32	c;
	FILE	*f;

	raw = malloc ((w * 3 + 1) * h);
	zlen = compressBound ((w * 3 + 1) * h);
	z = malloc (zlen);
	if (!raw || !z)
	{
		free (raw); free (z);
		return false;
	}
	p = raw;
#ifdef GLQUAKE
	// the finished frame from the back buffer, bottom row first in GL: flipped here
	{
		byte *rgb = malloc (w * 3 * h);
		if (!rgb)
		{
			free (raw); free (z);
			return false;
		}
		glPixelStorei (GL_PACK_ALIGNMENT, 1);
		glReadBuffer (GL_BACK);
		glReadPixels (0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb);
		for (y = 0 ; y < h ; y++)
		{
			*p++ = 0;	// filter: none
			memcpy (p, rgb + (h - 1 - y) * w * 3, w * 3);
			p += w * 3;
		}
		free (rgb);
	}
	(void)c; (void)x;
#else
	for (y = 0 ; y < h ; y++)
	{
		byte *src = vid.buffer + y * vid.rowbytes;
		*p++ = 0;	// filter: none
		for (x = 0 ; x < w ; x++)
		{
			c = vid_palette32[src[x]];
			*p++ = (c >> 16) & 0xff;
			*p++ = (c >> 8) & 0xff;
			*p++ = c & 0xff;
		}
	}
#endif
	if (compress2 (z, &zlen, raw, (w * 3 + 1) * h, 6) != Z_OK)
	{
		free (raw); free (z);
		return false;
	}

	f = fopen (path, "wb");
	if (!f)
	{
		free (raw); free (z);
		return false;
	}
	ihdr[0] = w >> 24; ihdr[1] = w >> 16; ihdr[2] = w >> 8; ihdr[3] = w;
	ihdr[4] = h >> 24; ihdr[5] = h >> 16; ihdr[6] = h >> 8; ihdr[7] = h;
	ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
	fwrite (sig, 1, 8, f);
	PNG_Chunk (f, "IHDR", ihdr, 13);
	PNG_Chunk (f, "IDAT", z, zlen);
	PNG_Chunk (f, "IEND", NULL, 0);
	fclose (f);
	free (raw);
	free (z);
	return true;
}

/*
=============================================================================
commands
=============================================================================
*/

static void Agent_SetPos_f (void)
{
	edict_t	*ent;
	vec3_t	origin, angles;
	int		i;

	if (Cmd_Argc () != 4 && Cmd_Argc () != 7)
	{
		Con_Printf ("usage: setpos x y z [pitch yaw roll]\n");
		return;
	}
	if (!sv.active || !svs.clients[0].active || !(ent = svs.clients[0].edict))
	{
		Con_Printf ("setpos: no local server/player\n");
		return;
	}
	for (i = 0 ; i < 3 ; i++)
		origin[i] = Q_atof (Cmd_Argv (1 + i));
	if (Cmd_Argc () == 7)
		for (i = 0 ; i < 3 ; i++)
			angles[i] = Q_atof (Cmd_Argv (4 + i));
	else
		VectorCopy (cl.viewangles, angles);

	VectorCopy (origin, ent->v.origin);
	ent->v.velocity[0] = ent->v.velocity[1] = ent->v.velocity[2] = 0;
	VectorCopy (angles, ent->v.angles);
	VectorCopy (angles, ent->v.v_angle);
	ent->v.fixangle = 1;		// server sends svc_setangle
	ent->v.flags = (int)ent->v.flags & ~FL_ONGROUND;
	SV_LinkEdict (ent, false);

	VectorCopy (angles, cl.viewangles);
	Con_Printf ("setpos %.1f %.1f %.1f %.1f %.1f %.1f\n",
		origin[0], origin[1], origin[2], angles[0], angles[1], angles[2]);
}

static void Agent_GetPos_f (void)
{
	vec3_t	origin, angles;

	Agent_GetPosition (origin, angles);
	Con_Printf ("setpos %.1f %.1f %.1f %.1f %.1f %.1f\n",
		origin[0], origin[1], origin[2], angles[0], angles[1], angles[2]);
}

static void Agent_WhenReady_f (void)
{
	if (Cmd_Argc () < 2)
	{
		Con_Printf ("usage: agent_when_ready <commands>\n");
		return;
	}
	Agent_Queue (-1, Agent_ArgsAfter (0));
}

static void Agent_Sleep_f (void)
{
	if (Cmd_Argc () < 3)
	{
		Con_Printf ("usage: agent_sleep <frames> <commands>\n");
		return;
	}
	Agent_Queue (Q_atoi (Cmd_Argv (1)), Agent_ArgsAfter (1));
}

static void Agent_Capture_f (void)
{
	if (Cmd_Argc () < 2)
	{
		Con_Printf ("usage: agent_capture <file.png>\n");
		return;
	}
	if (Cmd_Argc () >= 3)
	{
		// agent_capture <file.png> <state.json>
		Q_strncpy (capture_path, Cmd_Argv (1), sizeof(capture_path) - 1);
		Q_strncpy (capture_state, Cmd_Argv (2), sizeof(capture_state) - 1);
	}
	else
	{
		Q_strncpy (capture_path, Agent_ArgsAfter (0), sizeof(capture_path) - 1);
		capture_state[0] = 0;
	}
	capture_path[sizeof(capture_path) - 1] = 0;
	capture_state[sizeof(capture_state) - 1] = 0;
	capture_requested = true;
}

static void Agent_Bench_f (void)
{
	if (Cmd_Argc () < 3)
	{
		Con_Printf ("usage: agent_bench <frames> <file.json>\n");
		return;
	}
	memset (&bench, 0, sizeof(bench));
	bench.frames_total = bench.frames_left = Q_atoi (Cmd_Argv (1));
	if (bench.frames_total <= 0)
		bench.frames_total = bench.frames_left = 60;
	Q_strncpy (bench.path, Agent_ArgsAfter (1), sizeof(bench.path) - 1);
	bench.frame_ms_min = bench.render_ms_min = 1e9;
	bench.last_framecount = r_framecount;
	bench.last_csurf = c_surf;
}

static void Agent_Info_f (void)
{
	FILE	*f;

	if (Cmd_Argc () >= 2)
	{
		f = fopen (Agent_ArgsAfter (0), "w");
		if (!f)
		{
			Con_Printf ("agent_info: can't write %s\n", Agent_ArgsAfter (0));
			return;
		}
	}
	else
		f = stdout;
	fprintf (f, "{\n");
	Agent_WriteState (f);
	fprintf (f, "\n}\n");
	if (f != stdout)
		fclose (f);
	else
		fflush (stdout);
	Agent_GetPos_f ();
}

static void Agent_At_f (void)
{
	if (Cmd_Argc () < 3)
	{
		Con_Printf ("usage: agent_at <seconds> <commands>  (server time, sv.time)\n");
		return;
	}
	if (numtimed == MAX_TIMED)
	{
		Con_Printf ("agent_at: too many pending commands (max %d)\n", MAX_TIMED);
		return;
	}
	timed[numtimed].time = atof (Cmd_Argv (1));	// a double: Q_atof rounds to a float
	Q_strncpy (timed[numtimed].text, Agent_ArgsAfter (1), sizeof(timed[0].text) - 1);
	timed[numtimed].text[sizeof(timed[0].text) - 1] = 0;
	numtimed++;
}

// a float as JSON: %.9g round-trips a 32-bit float; NaN/inf become null
static void Agent_JSONFloat (FILE *f, double v)
{
	if (v != v || v > 1e300 || v < -1e300)
		fputs ("null", f);
	else
		fprintf (f, "%.9g", v);
}

static void Agent_JSONVec (FILE *f, float *v)
{
	fputc ('[', f);
	Agent_JSONFloat (f, v[0]); fputs (", ", f);
	Agent_JSONFloat (f, v[1]); fputs (", ", f);
	Agent_JSONFloat (f, v[2]);
	fputc (']', f);
}

static void Agent_Ents_f (void)
{
	FILE	*f;
	char	path[MAX_OSPATH], *prefix = NULL, *cn;
	int		i, n = 0, plen = 0, flags;
	edict_t	*ent;

	if (Cmd_Argc () < 2)
	{
		Con_Printf ("usage: agent_ents <file.json> [classname-prefix]\n");
		return;
	}
	if (!sv.active)
	{
		Con_Printf ("agent_ents: no local server\n");
		return;
	}
	Q_strncpy (path, Cmd_Argv (1), sizeof(path) - 1);
	path[sizeof(path) - 1] = 0;
	if (Cmd_Argc () >= 3)
	{
		prefix = Cmd_Argv (2);
		plen = strlen (prefix);
	}
	f = fopen (path, "w");
	if (!f)
	{
		Con_Printf ("agent_ents: can't write %s\n", path);
		return;
	}
	fprintf (f, "{\n  \"map\": ");
	Agent_WriteJSONString (f, sv.name);
	fprintf (f, ",\n  \"skill\": %d,\n  \"time\": %.17g,\n  \"source\": \"game\",\n  \"filter\": ", (int)skill.value, sv.time);
	Agent_WriteJSONString (f, prefix ? prefix : "");
	fprintf (f, ",\n  \"entities\": [");
	for (i = 0 ; i < sv.num_edicts ; i++)
	{
		int ground, enemy;

		ent = EDICT_NUM (i);
		if (ent->free)
			continue;
		cn = PR_GetString (ent->v.classname);
		if (prefix && Q_strncmp (cn, prefix, plen))
			continue;
		flags = (int)ent->v.flags;
		ground = (flags & FL_ONGROUND) ? NUM_FOR_EDICT (PROG_TO_EDICT (ent->v.groundentity)) : -1;
		enemy = ent->v.enemy ? NUM_FOR_EDICT (PROG_TO_EDICT (ent->v.enemy)) : -1;
		fprintf (f, "%s\n    {\"num\": %d, \"classname\": ", n ? "," : "", i);
		Agent_WriteJSONString (f, cn);
		fputs (", \"targetname\": ", f);
		Agent_WriteJSONString (f, PR_GetString (ent->v.targetname));
		fputs (", \"target\": ", f);
		Agent_WriteJSONString (f, PR_GetString (ent->v.target));
		fputs (", \"model\": ", f);
		Agent_WriteJSONString (f, PR_GetString (ent->v.model));
		fputs (",\n     \"origin\": ", f);   Agent_JSONVec (f, ent->v.origin);
		fputs (", \"angles\": ", f);   Agent_JSONVec (f, ent->v.angles);
		fputs (",\n     \"mins\": ", f);   Agent_JSONVec (f, ent->v.mins);
		fputs (", \"maxs\": ", f);     Agent_JSONVec (f, ent->v.maxs);
		fputs (", \"velocity\": ", f); Agent_JSONVec (f, ent->v.velocity);
		fputs (",\n     \"health\": ", f); Agent_JSONFloat (f, ent->v.health);
		fprintf (f, ", \"takedamage\": %d, \"deadflag\": %d, \"movetype\": %d, \"solid\": %d",
			(int)ent->v.takedamage, (int)ent->v.deadflag, (int)ent->v.movetype, (int)ent->v.solid);
		fprintf (f, ", \"flags\": %d, \"onground\": %s, \"groundentity\": %d, \"waterlevel\": %d",
			flags, (flags & FL_ONGROUND) ? "true" : "false", ground, (int)ent->v.waterlevel);
		fputs (",\n     \"frame\": ", f); Agent_JSONFloat (f, ent->v.frame);
		fputs (", \"nextthink\": ", f); Agent_JSONFloat (f, ent->v.nextthink);
		fprintf (f, ", \"enemy\": %d, \"spawnflags\": %d}", enemy, (int)ent->v.spawnflags);
		n++;
	}
	fprintf (f, "%s]\n}\n", n ? "\n  " : "");
	fclose (f);
	Con_Printf ("agent_ents: %d entities -> %s\n", n, path);
}

int Key_StringToKeynum (char *str);	// keys.c

// agent_key <key>: press and release a key, as if typed (key names as for bind)
static void Agent_Key_f (void)
{
	int key;

	if (Cmd_Argc () != 2)
	{
		Con_Printf ("usage: agent_key <key>\n");
		return;
	}
	key = Key_StringToKeynum (Cmd_Argv (1));
	if (key < 0)
	{
		Con_Printf ("agent_key: unknown key %s\n", Cmd_Argv (1));
		return;
	}
	Key_Event (key, true);
	Key_Event (key, false);
}

static void Agent_Quit_f (void)
{
	fflush (stdout);
	SDL_Quit ();
	exit (0);
}

/*
=============================================================================
frame hook (called from VID_Update with the finished frame in vid.buffer)
=============================================================================
*/

static void Agent_BenchFinish (void)
{
	FILE	*f;
	int		n = bench.samples ? bench.samples : 1;
	int		fn = bench.frame_samples ? bench.frame_samples : 1;
	double	avg_frame = bench.frame_ms_sum / fn;
	double	avg_render = bench.render_ms_sum / n;
	double	avg_present = bench.present_ms_sum / n;

	f = fopen (bench.path, "w");
	if (!f)
	{
		Con_Printf ("agent_bench: can't write %s\n", bench.path);
		return;
	}
	fprintf (f, "{\n");
	fprintf (f, "  \"bench\": {\n");
	fprintf (f, "    \"frames\": %d,\n", bench.samples);
	fprintf (f, "    \"frames_3d\": %d,\n", bench.frames_3d);
	fprintf (f, "    \"fps\": %.2f,\n", avg_frame > 0 ? 1000.0 / avg_frame : 0);
	fprintf (f, "    \"fps_note\": \"fps is capped at 72 by Host_FilterTime (vanilla); fps_uncapped = 1000/(render_ms+present_ms)\",\n");
	fprintf (f, "    \"fps_uncapped\": %.2f,\n", (avg_render + avg_present) > 0 ? 1000.0 / (avg_render + avg_present) : 0);
	fprintf (f, "    \"frame_ms\": {\"avg\": %.3f, \"min\": %.3f, \"max\": %.3f},\n", avg_frame, bench.frame_ms_min < 1e9 ? bench.frame_ms_min : 0, bench.frame_ms_max);
	fprintf (f, "    \"render_ms\": {\"avg\": %.3f, \"min\": %.3f, \"max\": %.3f, \"note\": \"R_RenderView start to frame complete (3D view + 2D overlays)\"},\n",
		avg_render, bench.render_ms_min < 1e9 ? bench.render_ms_min : 0, bench.render_ms_max);
	fprintf (f, "    \"present_ms\": {\"avg\": %.3f, \"note\": \"8-bit to RGBA conversion + SDL present\"},\n", avg_present);
	fprintf (f, "    \"per_frame_avg\": {\n");
	fprintf (f, "      \"faceclip\": %.1f,\n", bench.faceclip / n);
	fprintf (f, "      \"polys_considered\": %.1f,\n", bench.polys / n);
	fprintf (f, "      \"polys_drawn\": %.1f,\n", bench.drawnpolys / n);
	fprintf (f, "      \"alias_models_drawn\": %.1f,\n", bench.amodels / n);
	fprintf (f, "      \"visible_entities\": %.1f,\n", bench.visedicts / n);
	fprintf (f, "      \"surfcache_builds\": %.1f,\n", bench.surfcache_builds / n);
	fprintf (f, "      \"out_of_surfaces\": %.1f,\n", bench.outofsurfs / n);
	fprintf (f, "      \"out_of_edges\": %.1f\n", bench.outofedges / n);
	fprintf (f, "    },\n");
	fprintf (f, "    \"max_polys_drawn\": %d,\n", bench.max_drawnpolys);
	fprintf (f, "    \"r_cnumsurfs\": %d\n", r_cnumsurfs);
	fprintf (f, "  },\n");
	Agent_WriteState (f);
	fprintf (f, "\n}\n");
	fclose (f);

	Con_Printf ("agent_bench: %d frames, %.1f fps (uncapped %.1f), render %.2f ms, %.0f polys -> %s\n",
		bench.samples, avg_frame > 0 ? 1000.0 / avg_frame : 0,
		(avg_render + avg_present) > 0 ? 1000.0 / (avg_render + avg_present) : 0,
		avg_render, bench.drawnpolys / n, bench.path);
}

void Agent_Frame (void)
{
	int		i;
	double	now = Sys_FloatTime ();
	qboolean rendered3d = (r_framecount != last_framecount);

	last_framecount = r_framecount;

	// GE timing addition: the first frame drawn in the map ends its load
	if (load_on && rendered3d && Agent_InGame ())
	{
		Agent_LoadStage ("frame.first");
	}

	// benchmark sampling
	if (bench.frames_left > 0)
	{
		double render_ms = rendered3d ? (now - r_time1) * 1000.0 : 0;

		if (bench.last_time > 0)
		{
			double frame_ms = (now - bench.last_time) * 1000.0;
			bench.frame_ms_sum += frame_ms;
			if (frame_ms < bench.frame_ms_min) bench.frame_ms_min = frame_ms;
			if (frame_ms > bench.frame_ms_max) bench.frame_ms_max = frame_ms;
			bench.frame_samples++;
		}
		bench.last_time = now;

		bench.render_ms_sum += render_ms;
		if (render_ms < bench.render_ms_min) bench.render_ms_min = render_ms;
		if (render_ms > bench.render_ms_max) bench.render_ms_max = render_ms;
		bench.present_ms_sum += vid_present_ms;
		if (rendered3d)
		{
			bench.frames_3d++;
			bench.faceclip += c_faceclip;
			bench.polys += r_polycount;
			bench.drawnpolys += r_drawnpolycount;
			bench.amodels += r_amodels_drawn;
			bench.visedicts += cl_numvisedicts;
			bench.outofsurfs += r_outofsurfaces;
			bench.outofedges += r_outofedges;
			if (r_drawnpolycount > bench.max_drawnpolys)
				bench.max_drawnpolys = r_drawnpolycount;
		}
		bench.surfcache_builds += c_surf - bench.last_csurf;
		bench.last_csurf = c_surf;
		bench.samples++;

		if (--bench.frames_left == 0)
			Agent_BenchFinish ();
	}

	// screenshot of this (finished) frame
	if (capture_requested)
	{
		capture_requested = false;
		if (Agent_WritePNG (capture_path))
			Con_Printf ("agent_capture: wrote %s (%dx%d)\n", capture_path, vid.width, vid.height);
		else
			Con_Printf ("agent_capture: failed to write %s\n", capture_path);
		if (capture_state[0])
		{
			// the state of the frame just captured
			FILE *f = fopen (capture_state, "w");
			if (f)
			{
				fprintf (f, "{\n");
				Agent_WriteState (f);
				fprintf (f, "\n}\n");
				fclose (f);
			}
			else
				Con_Printf ("agent_capture: can't write %s\n", capture_state);
		}
	}

	// commands waiting for a server time
	for (i = 0 ; i < numtimed ; )
	{
		if (sv.active && sv.time >= timed[i].time)
		{
			Cbuf_AddText (timed[i].text);
			Cbuf_AddText ("\n");
			memmove (&timed[i], &timed[i+1], (numtimed - i - 1) * sizeof(timed[0]));	// keep queue order
			numtimed--;
			continue;
		}
		i++;
	}

	// delayed commands
	for (i = 0 ; i < numpending ; )
	{
		pending_t *p = &pending[i];
		qboolean fire = false;

		if (p->frames < 0)
		{
			if (Agent_Ready () && rendered3d)
				fire = (++p->settle >= (int)agent_settle.value);
		}
		else if (--p->frames <= 0)
			fire = true;

		if (fire)
		{
			Cbuf_AddText (p->text);
			Cbuf_AddText ("\n");
			pending[i] = pending[--numpending];
			continue;
		}
		i++;
	}
}

void Agent_Init (void)
{
	Cvar_RegisterVariable (&agent_settle);
	Cvar_RegisterVariable (&agent_loadtimes);	// GE timing addition
	Cmd_AddCommand ("setpos", Agent_SetPos_f);
	Cmd_AddCommand ("getpos", Agent_GetPos_f);
	Cmd_AddCommand ("agent_when_ready", Agent_WhenReady_f);
	Cmd_AddCommand ("agent_sleep", Agent_Sleep_f);
	Cmd_AddCommand ("agent_capture", Agent_Capture_f);
	Cmd_AddCommand ("agent_bench", Agent_Bench_f);
	Cmd_AddCommand ("agent_info", Agent_Info_f);
	Cmd_AddCommand ("agent_quit", Agent_Quit_f);
	Cmd_AddCommand ("agent_key", Agent_Key_f);
	Cmd_AddCommand ("agent_ents", Agent_Ents_f);
	Cmd_AddCommand ("agent_at", Agent_At_f);
}
