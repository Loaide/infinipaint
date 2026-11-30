#pragma once
#include <stddef.h>
#include <stdint.h>
typedef unsigned int GLenum; typedef unsigned int GLuint;typedef int GLint;typedef int GLsizei;typedef long GLsizeiptr;typedef long GLintptr;typedef unsigned char GLboolean; typedef float GLfloat;typedef char GLchar;typedef unsigned int GLbitfield;
#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_FLOAT 0x1406
#define GL_FALSE 0
#define GL_TRIANGLES 0x0004
#define GL_ARRAY_BUFFER 0x8892
#define GL_STREAM_DRAW 0x88E0
#define GL_DYNAMIC_DRAW 0x88E8
#define GL_STATIC_DRAW 0x88E4
#define GL_BLEND 0x0BE2
#define GL_ONE 1
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_SCISSOR_TEST 0x0C11
#define GL_DITHER 0x0BD0
#define GL_ALPHA_BITS 0x0D55
#define GL_EXTENSIONS 0x1F03
#define GL_VERSION 0x1F02
#define GL_FUNC_ADD 0x8006
#define GL_DST_ALPHA 0x0304
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_ZERO 0
#define GL_TRUE 1
#define GL_NO_ERROR 0
#define GL_OUT_OF_MEMORY 0x0505
#ifdef __cplusplus
extern "C" {
#endif
void glDisable(GLenum);void glScissor(GLint,GLint,GLsizei,GLsizei);void glColorMask(GLboolean,GLboolean,GLboolean,GLboolean);
void glBlendEquation(GLenum);void glBlendFuncSeparate(GLenum,GLenum,GLenum,GLenum);void glUniform1i(GLint,GLint);
const unsigned char* glGetString(GLenum);void glGetIntegerv(GLenum,GLint*);
GLenum glGetError(void);
GLuint glCreateShader(GLenum);void glShaderSource(GLuint,GLsizei,const GLchar*const*,const GLint*);void glCompileShader(GLuint);void glGetShaderiv(GLuint,GLenum,GLint*);void glGetShaderInfoLog(GLuint,GLsizei,GLsizei*,GLchar*);void glDeleteShader(GLuint);GLuint glCreateProgram(void);void glAttachShader(GLuint,GLuint);void glBindAttribLocation(GLuint,GLuint,const GLchar*);void glLinkProgram(GLuint);void glGetProgramiv(GLuint,GLenum,GLint*);void glGetProgramInfoLog(GLuint,GLsizei,GLsizei*,GLchar*);void glDeleteProgram(GLuint);GLboolean glIsProgram(GLuint);GLboolean glIsBuffer(GLuint);void glDeleteBuffers(GLsizei,const GLuint*);void glGenBuffers(GLsizei,GLuint*);void glBindBuffer(GLenum,GLuint);void glBufferData(GLenum,GLsizeiptr,const void*,GLenum);void glBufferSubData(GLenum,GLintptr,GLsizeiptr,const void*);void glViewport(GLint,GLint,GLsizei,GLsizei);GLint glGetAttribLocation(GLuint,const GLchar*);GLint glGetUniformLocation(GLuint,const GLchar*);void glUseProgram(GLuint);void glUniform4f(GLint,GLfloat,GLfloat,GLfloat,GLfloat);void glUniform4fv(GLint,GLsizei,const GLfloat*);void glUniform2f(GLint,GLfloat,GLfloat);void glUniform1f(GLint,GLfloat);void glVertexAttribPointer(GLuint,GLint,GLenum,GLboolean,GLsizei,const void*);void glEnableVertexAttribArray(GLuint);void glDrawArrays(GLenum,GLint,GLsizei);void glClearColor(GLfloat,GLfloat,GLfloat,GLfloat);void glClear(GLbitfield);void glEnable(GLenum);void glBlendFunc(GLenum,GLenum);
#ifdef __cplusplus
}
#endif
// Additional declarations for the real-driver Linux RGBA regression.
typedef unsigned char GLubyte;
#define GL_CURRENT_PROGRAM 0x8B8D
#define GL_RENDERER 0x1F01
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401
#ifdef __cplusplus
extern "C" {
#endif
void glReadPixels(GLint,GLint,GLsizei,GLsizei,GLenum,GLenum,void*);
#ifdef __cplusplus
}
#endif
// Transient ordered-frame compositor (real GLES2 driver tests).
#define GL_DEPTH_TEST 0x0B71
#define GL_DEPTH_BUFFER_BIT 0x0100
#define GL_GEQUAL 0x0206
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_NEAREST 0x2600
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_DEPTH_COMPONENT16 0x81A5
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_MAX_TEXTURE_SIZE 0x0D33
#define GL_MAX_RENDERBUFFER_SIZE 0x84E8
#define GL_RED_BITS 0x0D52
#define GL_GREEN_BITS 0x0D53
#define GL_BLUE_BITS 0x0D54
#define GL_DEPTH_BITS 0x0D56
#ifdef __cplusplus
extern "C" {
#endif
void glGenTextures(GLsizei,GLuint*);void glDeleteTextures(GLsizei,const GLuint*);void glActiveTexture(GLenum);void glBindTexture(GLenum,GLuint);void glTexParameteri(GLenum,GLenum,GLint);void glTexImage2D(GLenum,GLint,GLint,GLsizei,GLsizei,GLint,GLenum,GLenum,const void*);
void glGenFramebuffers(GLsizei,GLuint*);void glDeleteFramebuffers(GLsizei,const GLuint*);void glBindFramebuffer(GLenum,GLuint);void glFramebufferTexture2D(GLenum,GLenum,GLenum,GLuint,GLint);GLenum glCheckFramebufferStatus(GLenum);
void glGenRenderbuffers(GLsizei,GLuint*);void glDeleteRenderbuffers(GLsizei,const GLuint*);void glBindRenderbuffer(GLenum,GLuint);void glRenderbufferStorage(GLenum,GLenum,GLsizei,GLsizei);void glFramebufferRenderbuffer(GLenum,GLenum,GLenum,GLuint);
void glClearDepthf(GLfloat);void glDepthRangef(GLfloat,GLfloat);void glDepthFunc(GLenum);void glDepthMask(GLboolean);
#ifdef __cplusplus
}
#endif


#define GL_TEXTURE1 0x84C1
#define GL_BYTE 0x1400
#define GL_UNSIGNED_SHORT 0x1403
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_SRC_ALPHA 0x0302
#define GL_SAMPLE_BUFFERS 0x80A8
#ifdef __cplusplus
extern "C" {
#endif
void glCopyTexSubImage2D(GLenum,GLint,GLint,GLint,GLint,GLint,GLsizei,GLsizei);
void glDrawElements(GLenum,GLsizei,GLenum,const void*);
void glDisableVertexAttribArray(GLuint);
#ifdef __cplusplus
}
#endif
