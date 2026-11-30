// macOS keeps OpenGL under <OpenGL/...>: id's glquake.h asks for <GL/gl.h> (tool build, not id's)
#include <OpenGL/gl.h>
// glquake.h uses APIENTRY before it defines it; Linux's gl.h defines it, macOS's does not.
#ifndef APIENTRY
#define APIENTRY /* */
#endif
