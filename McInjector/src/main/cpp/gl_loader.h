// Minimal OpenGL 3 Function Loader for bridge_121
#pragma once
#include <windows.h>
#include <GL/gl.h>

// Typedefs for Modern OpenGL functions we need for ImGui and Custom Rendering
typedef void (WINAPI * PFNGLACTIVETEXTUREPROC) (GLenum texture);
typedef void (WINAPI * PFNGLBINDBUFFERPROC) (GLenum target, GLuint buffer);
typedef void (WINAPI * PFNGLBINDVERTEXARRAYPROC) (GLuint array);
typedef void (WINAPI * PFNGLBUFFERDATAPROC) (GLenum target, ptrdiff_t size, const GLvoid *data, GLenum usage);
typedef void (WINAPI * PFNGLGENBUFFERSPROC) (GLsizei n, GLuint *buffers);
typedef void (WINAPI * PFNGLGENVERTEXARRAYSPROC) (GLsizei n, GLuint *arrays);
typedef void (WINAPI * PFNGLUSEPROGRAMPROC) (GLuint program);
typedef void (WINAPI * PFNGLUNIFORM1IPROC) (GLint location, GLint v0);
typedef void (WINAPI * PFNGLUNIFORMMATRIX4FVPROC) (GLint location, GLsizei count, GLboolean transpose, const GLfloat *value);

// Globals
extern PFNGLACTIVETEXTUREPROC glActiveTexture_;
extern PFNGLBINDBUFFERPROC glBindBuffer_;
extern PFNGLBINDVERTEXARRAYPROC glBindVertexArray_;
extern PFNGLBUFFERDATAPROC glBufferData_;
extern PFNGLGENBUFFERSPROC glGenBuffers_;
extern PFNGLGENVERTEXARRAYSPROC glGenVertexArrays_;
extern PFNGLUSEPROGRAMPROC glUseProgram_;
extern PFNGLUNIFORM1IPROC glUniform1i_;
extern PFNGLUNIFORMMATRIX4FVPROC glUniformMatrix4fv_;

bool LoadModernOpenGL();

// MinGW's <GL/gl.h> may not declare modern GL enums used while preserving
// Minecraft's render state around the ImGui backend and reading it back with
// glGetIntegerv. Both bridges need the same values, so they live here.
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM 0x8B8D
#endif
#ifndef GL_ACTIVE_TEXTURE
#define GL_ACTIVE_TEXTURE 0x84E0
#endif
#ifndef GL_TEXTURE_BINDING_2D
#define GL_TEXTURE_BINDING_2D 0x8069
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_ARRAY_BUFFER_BINDING
#define GL_ARRAY_BUFFER_BINDING 0x8894
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER_BINDING
#define GL_ELEMENT_ARRAY_BUFFER_BINDING 0x8895
#endif
#ifndef GL_VERTEX_ARRAY_BINDING
#define GL_VERTEX_ARRAY_BINDING 0x85B5
#endif
#ifndef GL_PIXEL_UNPACK_BUFFER
#define GL_PIXEL_UNPACK_BUFFER 0x88EC
#endif
#ifndef GL_PIXEL_UNPACK_BUFFER_BINDING
#define GL_PIXEL_UNPACK_BUFFER_BINDING 0x88EF
#endif
