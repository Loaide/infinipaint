#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/log.h>
#include <jni.h>
#include <array>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdlib>
static EGLDisplay d=EGL_NO_DISPLAY;
static EGLSurface s=EGL_NO_SURFACE;
static EGLContext c=EGL_NO_CONTEXT;
extern "C" int __android_log_print(int level,const char* tag,const char* format,...){
    if(!std::strcmp(tag,"IP_COVERAGE")&&std::strstr(format,"max_blend=")){
        va_list a;va_start(a,format);(void)va_arg(a,int);int max=va_arg(a,int);va_end(a);
        std::printf("verified Stage A coverage path: max_blend=%d\n",max);std::fflush(stdout);
        const char* expected=std::getenv("IP_EXPECT_MAX");if(expected&&max!=std::atoi(expected))std::abort();
    }
    if(level<ANDROID_LOG_ERROR)return 0;
    std::fprintf(stderr,"%s: ",tag);va_list ap;va_start(ap,format);int r=std::vfprintf(stderr,format,ap);va_end(ap);std::fputc('\n',stderr);return r;
}
static jboolean openSurface(int width,int height){
    d=eglGetDisplay(EGL_DEFAULT_DISPLAY);if(!d||!eglInitialize(d,nullptr,nullptr)||!eglBindAPI(EGL_OPENGL_ES_API))return false;
    const EGLint fmt[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_SAMPLE_BUFFERS,0,EGL_NONE};
    EGLConfig cfg=nullptr;EGLint n=0;if(!eglChooseConfig(d,fmt,&cfg,1,&n)||!n)return false;
    const EGLint size[]={EGL_WIDTH,width,EGL_HEIGHT,height,EGL_NONE},version[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    s=eglCreatePbufferSurface(d,cfg,size);c=eglCreateContext(d,cfg,EGL_NO_CONTEXT,version);
    return s&&c&&eglMakeCurrent(d,s,s,c);
}
extern "C" JNIEXPORT jboolean JNICALL Java_com_infinipaint_storage_StageAHostTest_glOpen(JNIEnv*,jclass){return openSurface(128,64);}
extern "C" JNIEXPORT jboolean JNICALL Java_com_infinipaint_storage_StageBHostTest_glOpenSized(JNIEnv*,jclass,jint w,jint h){return w>0&&h>0?openSurface(w,h):JNI_FALSE;}
extern "C" JNIEXPORT void JNICALL Java_com_infinipaint_storage_StageAHostTest_glClose(JNIEnv*,jclass){
    if(d){eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);if(c)eglDestroyContext(d,c);if(s)eglDestroySurface(d,s);eglTerminate(d);}d=nullptr;s=nullptr;c=nullptr;
}
extern "C" JNIEXPORT jbyteArray JNICALL Java_com_infinipaint_storage_StageAHostTest_pixels(JNIEnv* e,jclass){
    std::array<jbyte,128*64*4> data{};glReadPixels(0,0,128,64,GL_RGBA,GL_UNSIGNED_BYTE,data.data());if(glGetError()!=GL_NO_ERROR)return nullptr;
    auto a=e->NewByteArray(data.size());if(a)e->SetByteArrayRegion(a,0,data.size(),data.data());return a;
}
