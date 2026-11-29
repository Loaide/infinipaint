#pragma once
// Minimal EGL 1.x declarations for the Linux Mesa test only. Android uses
// its real SDK/NDK headers. No implementation or mock EGL symbols here.
#include <stdint.h>
typedef void* EGLDisplay;typedef void* EGLSurface;typedef void* EGLContext;typedef void* EGLConfig;typedef void* EGLNativeDisplayType;
typedef int32_t EGLint;typedef uint32_t EGLBoolean;typedef uint32_t EGLenum;
#define EGL_DEFAULT_DISPLAY ((EGLNativeDisplayType)0)
#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_NO_SURFACE ((EGLSurface)0)
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_RED_SIZE 0x3024
#define EGL_GREEN_SIZE 0x3023
#define EGL_BLUE_SIZE 0x3022
#define EGL_ALPHA_SIZE 0x3021
#define EGL_SURFACE_TYPE 0x3033
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_PBUFFER_BIT 0x0001
#define EGL_OPENGL_ES2_BIT 0x0004
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_SAMPLE_BUFFERS 0x3032
#define EGL_NONE 0x3038
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#ifdef __cplusplus
extern "C" {
#endif
EGLDisplay eglGetDisplay(EGLNativeDisplayType);
EGLBoolean eglInitialize(EGLDisplay,EGLint*,EGLint*);
EGLBoolean eglBindAPI(EGLenum);
EGLBoolean eglChooseConfig(EGLDisplay,const EGLint*,EGLConfig*,EGLint,EGLint*);
EGLBoolean eglGetConfigAttrib(EGLDisplay,EGLConfig,EGLint,EGLint*);
EGLSurface eglCreatePbufferSurface(EGLDisplay,EGLConfig,const EGLint*);
EGLContext eglCreateContext(EGLDisplay,EGLConfig,EGLContext,const EGLint*);
EGLBoolean eglMakeCurrent(EGLDisplay,EGLSurface,EGLSurface,EGLContext);
EGLBoolean eglDestroyContext(EGLDisplay,EGLContext);
EGLBoolean eglDestroySurface(EGLDisplay,EGLSurface);
EGLBoolean eglTerminate(EGLDisplay);
EGLint eglGetError(void);
#ifdef __cplusplus
}
#endif
