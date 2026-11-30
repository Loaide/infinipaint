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

#include "tablet/vector_live_port.hpp"
namespace {
using namespace engine;
std::optional<tablet::VectorLiveFrame> parkedVector;
std::vector<stroke::CurveSpan> parkedSpans;
}
extern "C" JNIEXPORT jboolean JNICALL Java_com_infinipaint_storage_StageAHostTest_vectorLiveProbe(JNIEnv*,jclass,jint phase){
    auto frame=tablet::tryVectorLiveFrame();if(!frame)return JNI_FALSE;
    if(phase==0){
        if(!frame->active.hasPoint||frame->active.stable.size()!=18||!frame->active.tail)return JNI_FALSE;
        parkedSpans.clear();frame->active.stable.visit(0,[](size_t,std::span<const stroke::CurveSpan> s){parkedSpans.insert(parkedSpans.end(),s.begin(),s.end());});parkedVector=frame;return JNI_TRUE;
    }
    if(!parkedVector||parkedSpans.empty())return JNI_FALSE;
    bool exact=true;parkedVector->active.stable.visit(0,[&](size_t at,std::span<const stroke::CurveSpan> spans){for(size_t i=0;i<spans.size();++i){auto& a=spans[i];auto& b=parkedSpans[at+i];exact&=a.ordinal==b.ordinal&&a.at(.37).x==b.at(.37).x&&a.at(.37).y==b.at(.37).y&&a.departure==b.departure&&a.arrival==b.arrival&&a.peak==b.peak;}});
    if(!exact)return JNI_FALSE;
    if(phase==1)return frame->active.hasPoint&&frame->active.stable.size()>parkedSpans.size()&&frame->active.id==parkedVector->active.id;
    if(phase==2){
        const bool ok=!frame->active.hasPoint&&frame->completeFrom(frame->base)&&frame->count>0&&frame->changes[frame->count-1].ink&&frame->changes[frame->count-1].ink->samples.size()==20;
        parkedVector.reset();parkedSpans.clear();return ok;
    }
    if(phase==3){const bool ok=!frame->active.hasPoint;parkedVector.reset();parkedSpans.clear();return ok;}
    return JNI_FALSE;
}

namespace {
// Host-only consumer of the source receipt. No EGL surface, GPU or claims
// about physical presentation. It exercises the backend ownership contract.
std::optional<tablet::VectorFrameLease> vectorLease;
uint64_t vectorResourceDestructions=0;
struct HostVectorBase final : tablet::VectorBaseResource {
    explicit HostVectorBase(tablet::VectorBaseStamp s):VectorBaseResource(s){}
    ~HostVectorBase() override{++vectorResourceDestructions;}
};
}
extern "C" JNIEXPORT jboolean JNICALL Java_com_infinipaint_storage_StageAHostTest_vectorConsumer(JNIEnv*,jclass,jboolean enable){return tablet::selectVectorConsumer(enable);}
extern "C" JNIEXPORT jlong JNICALL Java_com_infinipaint_storage_StageAHostTest_vectorGeneration(JNIEnv*,jclass){return jlong(tablet::vectorConsumerGeneration());}
extern "C" JNIEXPORT jboolean JNICALL Java_com_infinipaint_storage_StageAHostTest_vectorInvalidate(JNIEnv*,jclass){return tablet::invalidateVectorConsumer();}
extern "C" JNIEXPORT jboolean JNICALL Java_com_infinipaint_storage_StageAHostTest_vectorAcquire(JNIEnv*,jclass,jlong hi,jlong lo,jlong scene,jlong generation,jlong serial,jlong revision,jdouble left,jdouble top,jdouble right,jdouble bottom){
    tablet::VectorBaseStamp stamp{};for(int i=0;i<8;++i){stamp.doc[i]=uint8_t(uint64_t(hi)>>(56-i*8));stamp.doc[8+i]=uint8_t(uint64_t(lo)>>(56-i*8));}
    stamp.scene=uint64_t(scene);stamp.generation=uint64_t(generation);stamp.serial=uint64_t(serial);stamp.revision=revision;
    stamp.left=left;stamp.top=top;stamp.right=right;stamp.bottom=bottom;
    try{
        auto resource=std::make_shared<HostVectorBase>(stamp);
        auto candidate=tablet::tryVectorFrame(resource);
        if(!candidate)return JNI_FALSE;
        if(vectorLease)std::abort();
        vectorLease.emplace(std::move(*candidate));
        // The frame now owns the backend resource even if producer drops it.
        return resource.use_count()==2?JNI_TRUE:JNI_FALSE;
    }catch(const std::bad_alloc&){return JNI_FALSE;}
}
extern "C" JNIEXPORT jboolean JNICALL Java_com_infinipaint_storage_StageAHostTest_vectorAck(JNIEnv*,jclass){return vectorLease&&vectorLease->acknowledgePresented();}
extern "C" JNIEXPORT void JNICALL Java_com_infinipaint_storage_StageAHostTest_vectorRelease(JNIEnv*,jclass){vectorLease.reset();}
extern "C" JNIEXPORT jlongArray JNICALL Java_com_infinipaint_storage_StageAHostTest_vectorFrameInfo(JNIEnv* env,jclass){
    if(!vectorLease)return nullptr;
    const auto& f=vectorLease->live();const auto& active=f.active;
    const auto* last=f.count?&f.changes[f.count-1]:nullptr;
    const std::array<jlong,16> data{jlong(f.base),jlong(f.visible),jlong(f.count),jlong(active.stable.size()),jlong(bool(active.tail)),jlong(active.hasPoint),
        jlong(last&&last->ink?last->ink->samples.size():0),jlong(last&&last->clear),jlong(vectorLease->base().revision),jlong(f.sequence),jlong(vectorResourceDestructions),jlong(active.tailRevision),jlong(last?last->sealed.stable.size():0),jlong(last?last->sealed.id:0),jlong(last&&last->sealed.tail),jlong(last&&vectorLease->appendVisible(f.count-1))};
    auto out=env->NewLongArray(data.size());if(out)env->SetLongArrayRegion(out,0,data.size(),data.data());return out;
}
