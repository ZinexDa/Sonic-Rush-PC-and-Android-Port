/* Minimal OpenGL 2.1 / OpenGL ES 2.0 unified loader (zero external GLAD/GLEW dependency). */
#ifndef SRPC_GL_LOADER_H
#define SRPC_GL_LOADER_H

#if defined(__ANDROID__) || defined(SRPC_GLES2)
#define SRPC_USE_GLES2 1
#include "sdl_compat.h"
#include <GLES2/gl2.h>
#define SRPC_GL_CLEAR_DEPTH(d) glClearDepthf((GLclampf)(d))
static inline int srpc_gl_load_procs(void) { return 0; }
#else
#define SRPC_USE_GLES2 0
#include "sdl_compat.h"
#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL_opengl_glext.h>
#define SRPC_GL_CLEAR_DEPTH(d) glClearDepth((GLclampd)(d))

/* Function pointers for OpenGL 2.0/2.1 core entry points (Windows opengl32.dll only exports 1.1). */
#define SRPC_GL_PROCS(X) \
    X(PFNGLCREATESHADERPROC,            glCreateShader) \
    X(PFNGLSHADERSOURCEPROC,            glShaderSource) \
    X(PFNGLCOMPILESHADERPROC,           glCompileShader) \
    X(PFNGLGETSHADERIVPROC,             glGetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC,        glGetShaderInfoLog) \
    X(PFNGLDELETESHADERPROC,            glDeleteShader) \
    X(PFNGLCREATEPROGRAMPROC,           glCreateProgram) \
    X(PFNGLATTACHSHADERPROC,            glAttachShader) \
    X(PFNGLBINDATTRIBLOCATIONPROC,      glBindAttribLocation) \
    X(PFNGLLINKPROGRAMPROC,             glLinkProgram) \
    X(PFNGLGETPROGRAMIVPROC,            glGetProgramiv) \
    X(PFNGLGETPROGRAMINFOLOGPROC,       glGetProgramInfoLog) \
    X(PFNGLUSEPROGRAMPROC,              glUseProgram) \
    X(PFNGLDELETEPROGRAMPROC,           glDeleteProgram) \
    X(PFNGLGETUNIFORMLOCATIONPROC,      glGetUniformLocation) \
    X(PFNGLUNIFORM1IPROC,               glUniform1i) \
    X(PFNGLUNIFORM1FPROC,               glUniform1f) \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
    X(PFNGLDISABLEVERTEXATTRIBARRAYPROC,glDisableVertexAttribArray) \
    X(PFNGLVERTEXATTRIBPOINTERPROC,     glVertexAttribPointer) \
    X(PFNGLACTIVETEXTUREPROC,           glActiveTexture) \
    X(PFNGLGENBUFFERSPROC,              glGenBuffers) \
    X(PFNGLBINDBUFFERPROC,              glBindBuffer) \
    X(PFNGLBUFFERDATAPROC,              glBufferData) \
    X(PFNGLDELETEBUFFERSPROC,           glDeleteBuffers)

#define SRPC_GL_DECL(type, name) static type srpc_##name = NULL;
SRPC_GL_PROCS(SRPC_GL_DECL)
#undef SRPC_GL_DECL

#define glCreateShader             srpc_glCreateShader
#define glShaderSource             srpc_glShaderSource
#define glCompileShader            srpc_glCompileShader
#define glGetShaderiv              srpc_glGetShaderiv
#define glGetShaderInfoLog         srpc_glGetShaderInfoLog
#define glDeleteShader             srpc_glDeleteShader
#define glCreateProgram            srpc_glCreateProgram
#define glAttachShader             srpc_glAttachShader
#define glBindAttribLocation       srpc_glBindAttribLocation
#define glLinkProgram              srpc_glLinkProgram
#define glGetProgramiv             srpc_glGetProgramiv
#define glGetProgramInfoLog        srpc_glGetProgramInfoLog
#define glUseProgram               srpc_glUseProgram
#define glDeleteProgram            srpc_glDeleteProgram
#define glGetUniformLocation       srpc_glGetUniformLocation
#define glUniform1i                srpc_glUniform1i
#define glUniform1f                srpc_glUniform1f
#define glEnableVertexAttribArray  srpc_glEnableVertexAttribArray
#define glDisableVertexAttribArray srpc_glDisableVertexAttribArray
#define glVertexAttribPointer      srpc_glVertexAttribPointer
#define glActiveTexture            srpc_glActiveTexture
#define glGenBuffers               srpc_glGenBuffers
#define glBindBuffer               srpc_glBindBuffer
#define glBufferData               srpc_glBufferData
#define glDeleteBuffers            srpc_glDeleteBuffers

static inline int srpc_gl_load_procs(void) {
    int missing = 0;
#define SRPC_GL_LOAD(type, name) \
    do { \
        srpc_##name = (type)SDL_GL_GetProcAddress(#name); \
        if (!srpc_##name) missing++; \
    } while (0);
    SRPC_GL_PROCS(SRPC_GL_LOAD)
#undef SRPC_GL_LOAD
    return missing == 0 ? 0 : -1;
}
#endif

#endif /* SRPC_GL_LOADER_H */
