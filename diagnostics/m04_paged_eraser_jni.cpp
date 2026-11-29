// Host-only whole-record oracle for the existing resident eraser semantics.
// No spatial index, span file, packet selection, or paged editor is used here.
#include "document/canonical_stream.hpp"
#include "document/eraser.hpp"
#include "tablet/v1_span_vertices.hpp"
#include <jni.h>
#include <stdexcept>
using namespace engine;
namespace sp=tablet::spans;
namespace {
void check(bool value){if(!value)throw std::runtime_error("eraser oracle fixture");}
struct Mesh {std::vector<sp::V1Vertex> chords;double dx=0,dy=0;};
bool emit(void* context,const document::ReplaySpan& span){
    if(span.kind!=document::ReplaySpan::Curve&&span.kind!=document::ReplaySpan::Terminal)return true;
    auto& m=*static_cast<Mesh*>(context);
    return span.chords([&](float ax,float ay,float bx,float by,float r0,float r1){
        sp::V1Chord chord{};sp::SpanBounds bounds{};
        if(!sp::chordVertices(ax,ay,bx,by,r0,r1,m.dx,m.dy,chord,bounds))return false;
        m.chords.push_back(chord.front());return true;
    });
}
Mesh replay(JNIEnv* e,jbyteArray header,jbyteArray raw){
    document::wire::Header h{};check(header&&raw&&e->GetArrayLength(header)==jsize(h.size()));
    e->GetByteArrayRegion(header,0,h.size(),reinterpret_cast<jbyte*>(h.data()));check(!e->ExceptionCheck());
    document::Brush brush{};Mesh mesh{};check(document::wire::readHeader(h,brush,mesh.dx,mesh.dy));
    const auto bytes=e->GetArrayLength(raw);check(bytes>0&&bytes%document::wire::sampleBytes==0);
    auto stream=document::CanonicalStream::create(brush);check(bool(stream));
    std::array<uint8_t,64*document::wire::sampleBytes> wire{};std::array<input::RawInputPoint,64> samples{};double previous=-1;
    for(jsize offset=0;offset<bytes;){const auto n=std::min<jsize>(wire.size(),bytes-offset);e->GetByteArrayRegion(raw,offset,n,reinterpret_cast<jbyte*>(wire.data()));check(!e->ExceptionCheck());
        auto points=std::span(samples).first(n/document::wire::sampleBytes);check(document::wire::readSamples(std::span(wire).first(n),previous,points));previous=points.back().timestamp;
        check(stream.value().append(points,&mesh,emit));offset+=n;}
    check(stream.value().finish(&mesh,emit));return mesh;
}
}
extern "C" JNIEXPORT jlongArray JNICALL Java_com_infinipaint_storage_PagedSqliteHostTest_eraserOracle(JNIEnv* e,jclass,jlongArray ids,jobjectArray headers,jobjectArray samples,jdoubleArray path,jdouble tolerance){
    try{
        const auto n=e->GetArrayLength(ids),p=e->GetArrayLength(path);check(n>=0&&p>=2&&p%2==0&&e->GetArrayLength(headers)==n&&e->GetArrayLength(samples)==n);
        std::vector<jlong> order(n),selected;std::vector<double> points(p);e->GetLongArrayRegion(ids,0,n,order.data());e->GetDoubleArrayRegion(path,0,p,points.data());check(!e->ExceptionCheck());
        std::vector<std::map<double,double>> coverage(p/2);
        for(jsize row=n;row>0;){--row;auto h=static_cast<jbyteArray>(e->GetObjectArrayElement(headers,row));auto raw=static_cast<jbyteArray>(e->GetObjectArrayElement(samples,row));check(!e->ExceptionCheck());
            auto mesh=replay(e,h,raw);e->DeleteLocalRef(h);e->DeleteLocalRef(raw);bool exposed=false;
            // Original resident loop: newest stroke first, each path segment,
            // then all spline chords (never use any derived candidate bounds).
            for(jsize i=p>2?2:0;i<p;i+=2){auto& cover=coverage[i/2];const auto a=i?i-2:0;core::Vec2 start{points[a],points[a+1]},end{points[i],points[i+1]};
                for(const auto& v:mesh.chords){if(cover.size()==1&&cover.begin()->first==0&&cover.begin()->second==1)break;
                    exposed|=document::expose(cover,document::clipInk(start,end,{v.x,v.y},{v.x+v.len*v.dirX,v.y+v.len*v.dirY},v.radius+tolerance,v.endRadius+tolerance));}}
            if(exposed)selected.push_back(order[row]);
        }
        auto out=e->NewLongArray(jsize(selected.size()));if(out&&!selected.empty())e->SetLongArrayRegion(out,0,jsize(selected.size()),selected.data());return out;
    }catch(...){return nullptr;}
}
