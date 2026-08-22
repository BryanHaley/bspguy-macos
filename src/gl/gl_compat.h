#pragma once

// macOS has no GLEW binary in the glew submodule, but OpenGL.framework exports every
// GL 2.1 entry point directly, so no extension loader is needed there.
#ifdef __APPLE__

#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>

#define glewInit() 0

// the legacy 2.1 profile only exposes the APPLE flavor of vertex array objects
#define glGenVertexArrays glGenVertexArraysAPPLE
#define glBindVertexArray glBindVertexArrayAPPLE

#ifndef GL_TEXTURE_2D_ARRAY
#define GL_TEXTURE_2D_ARRAY GL_TEXTURE_2D_ARRAY_EXT
#endif
#ifndef GL_MAX_ARRAY_TEXTURE_LAYERS
#define GL_MAX_ARRAY_TEXTURE_LAYERS GL_MAX_ARRAY_TEXTURE_LAYERS_EXT
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F GL_RGBA32F_ARB
#endif

#else

#include <GL/glew.h>

#endif
