// Host-only GL interposition regression guard; no production GL queries.
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
namespace {
void* lib(){static void* h=dlopen("libGL.so.1",RTLD_NOW|RTLD_LOCAL);if(!h)std::abort();return h;}
template<class T> T fn(const char* name){auto p=dlsym(lib(),name);if(!p)std::abort();return reinterpret_cast<T>(p);}
[[noreturn]] void reject(const char* reason){std::fprintf(stderr,"STAGE_C_VBO_GUARD: %s\n",reason);std::fflush(stderr);std::_Exit(86);}
}
extern "C" void glVertexAttribPointer(unsigned index,int size,unsigned type,unsigned char normalized,int stride,const void* pointer){
    static auto get=fn<void(*)(unsigned,int*)>("glGetIntegerv");
    static auto real=fn<void(*)(unsigned,int,unsigned,unsigned char,int,const void*)>("glVertexAttribPointer");
    int bound=0;get(0x8894,&bound); // GL_ARRAY_BUFFER_BINDING
    if(!bound)reject("client-side vertex array submitted");
    real(index,size,type,normalized,stride,pointer);
}
extern "C" void glDrawArrays(unsigned mode,int first,int count){
    static auto get=fn<void(*)(unsigned,int*)>("glGetIntegerv");
    static auto attr=fn<void(*)(unsigned,unsigned,int*)>("glGetVertexAttribiv");
    static auto isBuffer=fn<unsigned char(*)(unsigned)>("glIsBuffer");
    static auto real=fn<void(*)(unsigned,int,int)>("glDrawArrays");
    if(count==3){
        int n=0;get(0x8869,&n); // GL_MAX_VERTEX_ATTRIBS
        for(int i=0;i<n;++i){int enabled=0,bound=0;attr(i,0x8622,&enabled); // GL_VERTEX_ATTRIB_ARRAY_ENABLED
            if(enabled){attr(i,0x889F,&bound); // GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING
                if(!bound||!isBuffer(static_cast<unsigned>(bound)))reject("fullscreen draw has enabled attribute without a live VBO");}
        }
    }
    real(mode,first,count);
}
