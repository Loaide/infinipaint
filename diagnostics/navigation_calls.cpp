// Instrument the linked production GLES calls, not estimates derived from scene counts.
// This host-only harness owns one GL thread.
#include <GLES2/gl2.h>
#include <jni.h>
namespace { jlong bytes=0,allocations=0,draws=0; }
extern "C" {
void __real_glBufferData(GLenum,GLsizeiptr,const void*,GLenum);
void __real_glBufferSubData(GLenum,GLintptr,GLsizeiptr,const void*);
void __real_glDrawArrays(GLenum,GLint,GLsizei);
void __real_glDrawElements(GLenum,GLsizei,GLenum,const void*);
void __wrap_glBufferData(GLenum target,GLsizeiptr n,const void* p,GLenum use){
    ++allocations;if(p)bytes+=n;__real_glBufferData(target,n,p,use);
}
void __wrap_glBufferSubData(GLenum target,GLintptr offset,GLsizeiptr n,const void* p){
    bytes+=n;__real_glBufferSubData(target,offset,n,p);
}
void __wrap_glDrawArrays(GLenum mode,GLint first,GLsizei n){++draws;__real_glDrawArrays(mode,first,n);}
void __wrap_glDrawElements(GLenum mode,GLsizei n,GLenum type,const void* offsets){++draws;__real_glDrawElements(mode,n,type,offsets);}
JNIEXPORT jlongArray JNICALL Java_com_infinipaint_storage_NavigationHostTest_calls(JNIEnv* env,jclass){
    jlong a[]={bytes,allocations,draws};auto out=env->NewLongArray(3);if(out)env->SetLongArrayRegion(out,0,3,a);return out;
}
}
