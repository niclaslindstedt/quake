/*
loc.c -- string localization for the 2021 Quake re-release data.

The re-release progs.dat emits keys such as "$qc_got_item" instead of
literal text, with "{}" / "{0}" placeholders filled from the remaining
builtin arguments.  The English strings come from
localization/loc_english.txt (found anywhere in the search path).

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.
*/

#include "quakedef.h"

typedef struct
{
	char	*key;
	char	*value;
} locentry_t;

static locentry_t	*loc_entries;
static int			loc_numentries;
static qboolean		loc_initialized;

static void LOC_Load (void)
{
	FILE	*f;
	int		len, cap = 0;
	char	*buf, *p, *end, *key, *val, *out;

	loc_initialized = true;

	len = COM_FOpenFile ("localization/loc_english.txt", &f);
	if (!f)
		return;
	buf = malloc (len + 1);
	if (!buf || fread (buf, 1, len, f) != (size_t)len)
	{
		fclose (f);
		free (buf);
		return;
	}
	fclose (f);
	buf[len] = 0;

	p = buf;
	end = buf + len;
	while (p < end)
	{
		// key
		while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
			p++;
		if (p + 1 < end && p[0] == '/' && p[1] == '/')
		{
			while (p < end && *p != '\n') p++;
			continue;
		}
		key = p;
		while (p < end && *p != '=' && *p != '\n' && *p != ' ' && *p != '\t')
			p++;
		if (p >= end || *p == '\n')
			continue;
		*p++ = 0;
		while (p < end && *p != '"' && *p != '\n')
			p++;
		if (p >= end || *p != '"')
			continue;
		p++;
		// value, unescaped in place
		val = out = p;
		while (p < end && *p != '"' && *p != '\n')
		{
			if (*p == '\\' && p + 1 < end)
			{
				p++;
				if (*p == 'n') *out++ = '\n';
				else if (*p == 't') *out++ = '\t';
				else *out++ = *p;
				p++;
			}
			else
				*out++ = *p++;
		}
		if (p < end) p++;	// closing quote
		*out = 0;
		while (p < end && *p != '\n')	// trailing comment
			p++;

		if (loc_numentries == cap)
		{
			cap = cap ? cap * 2 : 1024;
			loc_entries = realloc (loc_entries, cap * sizeof(*loc_entries));
		}
		loc_entries[loc_numentries].key = key;
		loc_entries[loc_numentries].value = val;
		loc_numentries++;
	}
	Con_DPrintf ("Loaded %d localization strings\n", loc_numentries);
}

char *LOC_GetString (char *s)
{
	int i;

	if (!s || s[0] != '$')
		return s;
	if (!loc_initialized)
		LOC_Load ();
	for (i = 0 ; i < loc_numentries ; i++)
		if (!strcmp (loc_entries[i].key, s + 1))
			return loc_entries[i].value;
	return s;
}

qboolean LOC_HasPlaceholders (char *s)
{
	for ( ; *s ; s++)
		if (s[0] == '{' && (s[1] == '}' || (s[1] >= '0' && s[1] <= '9' && s[2] == '}')))
			return true;
	return false;
}

/*
LOC_Format: expand "{}" (next argument) and "{N}" (argument N)
*/
void LOC_Format (char *format, char **args, int numargs, char *out, int outsize)
{
	int		next = 0, idx, len = 0, n;
	char	*arg;

	while (*format && len < outsize - 1)
	{
		idx = -1;
		if (format[0] == '{' && format[1] == '}')
		{
			idx = next++;
			format += 2;
		}
		else if (format[0] == '{' && format[1] >= '0' && format[1] <= '9' && format[2] == '}')
		{
			idx = format[1] - '0';
			format += 3;
		}
		if (idx < 0)
		{
			out[len++] = *format++;
			continue;
		}
		arg = (idx < numargs) ? args[idx] : "";
		n = strlen (arg);
		if (n > outsize - 1 - len)
			n = outsize - 1 - len;
		memcpy (out + len, arg, n);
		len += n;
	}
	out[len] = 0;
}
