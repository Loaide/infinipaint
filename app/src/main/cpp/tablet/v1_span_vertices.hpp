#pragma once
#include "tablet/span_store.hpp"
namespace engine::tablet::spans {
// Exact v1 GLES2 descriptor layout. Translation is applied after the
// unshifted float direction/length calculation, just like canonical replay.
struct V1Vertex {float x,y,u,v,len,radius,endRadius,dirX,dirY;};
static_assert(sizeof(V1Vertex)==9*sizeof(float));
using V1Chord=std::array<V1Vertex,6>;
// Geometry-only indexed descriptor. Integer corners retain the exact
// v1 inputs. Paint is an immutable per-run palette slot, not interpolated RGBA.
struct CompactChordVertex {
    float x,y,len,radius,endRadius,dirX,dirY;
    int8_t u,v;
    uint8_t paletteIndex=0,padding=0;
};
static_assert(sizeof(CompactChordVertex)==32);
using CompactChord=std::array<CompactChordVertex,4>;
inline constexpr std::array<size_t,4> compactCorners{0,1,2,5};
inline constexpr std::array<uint16_t,6> compactTriangles{0,1,2,0,2,3};
inline constexpr size_t compactPaletteSlots=64;
inline CompactChord compactChord(const V1Vertex* vertices,uint8_t paintSlot) noexcept {
    CompactChord out{};
    for(size_t i=0;i<out.size();++i){
        const auto& v=vertices[compactCorners[i]];
        out[i]={v.x,v.y,v.len,v.radius,v.endRadius,v.dirX,v.dirY,int8_t(v.u),int8_t(v.v),paintSlot};
    }
    return out;
}
// A single geometry descriptor, no repeated corner data or palette slot.
// Same field order as the existing Vulkan benchmark. Still the v1 float
// numerical envelope: NOT the future certified local-origin representation.
struct ChordInstance {float x,y,len,radius,endRadius,dirX,dirY;};
static_assert(sizeof(ChordInstance)==28);
inline bool describeChord(float ax,float ay,float bx,float by,float a,float b,double tx,double ty,ChordInstance& out,SpanBounds& bounds) noexcept {
    if(!std::isfinite(ax)||!std::isfinite(ay)||!std::isfinite(bx)||!std::isfinite(by)||!std::isfinite(a)||!std::isfinite(b)||a<0||b<0||!std::isfinite(tx)||!std::isfinite(ty))return false;
    float dx=bx-ax,dy=by-ay,len=std::hypot(dx,dy);
    if(!std::isfinite(len))return false;
    if(len<.0001f){dx=1;dy=0;len=0;}else{dx/=len;dy/=len;}
    if(tx!=0||ty!=0){
        const double x=double(ax)+tx,y=double(ay)+ty;
        constexpr double limit=std::numeric_limits<float>::max()/1024.;
        if(!std::isfinite(x)||!std::isfinite(y)||std::abs(x)>limit||std::abs(y)>limit)return false;
        ax=float(x);ay=float(y);
    }
    constexpr double domain=16777216.;
    if(!std::isfinite(ax)||!std::isfinite(ay))return false;
    const double magnitude=std::max({std::abs(double(ax)),std::abs(double(ay)),double(len),double(a),double(b),1.});
    if(!std::isfinite(magnitude)||magnitude>domain)return false;
    const double pad=2*(std::max(double(a),double(b))+10.)+32.+64*std::numeric_limits<float>::epsilon()*magnitude;
    if(!bounds.include(ax,ay,double(ax)+double(dx)*len,double(ay)+double(dy)*len,pad))return false;
    out={ax,ay,len,a,b,dx,dy};return true;
}
inline bool chordVertices(float ax,float ay,float bx,float by,float a,float b,double tx,double ty,V1Chord& out,SpanBounds& bounds) noexcept {
    ChordInstance c{};if(!describeChord(ax,ay,bx,by,a,b,tx,ty,c,bounds))return false;
    static constexpr std::array<std::array<float,2>,6> corners{{{0,-1},{1,-1},{1,1},{0,-1},{1,1},{0,1}}};
    for(size_t i=0;i<out.size();++i)out[i]={c.x,c.y,corners[i][0],corners[i][1],c.len,c.radius,c.endRadius,c.dirX,c.dirY};
    return true;
}
inline bool encloses(SpanBounds a,SpanBounds b) noexcept {
    return valid(a)&&valid(b)&&a.minX<=b.minX&&a.minY<=b.minY&&a.maxX>=b.maxX&&a.maxY>=b.maxY;
}
// No partial packet is exposed on malformed extent or insufficient bounds.
template<size_t N> struct VertexPacketOf {std::array<V1Vertex,N> vertices{};uint32_t count=0;};
using VertexPacket=VertexPacketOf<6*98>;
using SingleChordPacket=VertexPacketOf<6>;
template<class Emit> inline bool visitInstances(const Packet& packet,double dx,double dy,Emit&& emit) {
    const auto& span=packet.span;
    if((span.kind!=ReplaySpan::Curve&&span.kind!=ReplaySpan::Terminal)||span.ordinal>=maxSpans||
       !packet.vertices.count||packet.vertices.count>6*98||packet.vertices.count%6||packet.vertices.first%6||packet.vertices.first>maxVertices-packet.vertices.count)return false;
    // ReplaySpan::chords converts tessellation steps to an integer. Reject
    // non-finite/overflowed coefficients and invalid pressure before calling it.
    if(!std::isfinite(span.radiusWorld)||span.radiusWorld<=0)return false;
    for(float v:{span.curve.departure,span.curve.arrival,span.curve.peak})if(!(v>=0&&v<=1))return false;
    for(float v:{span.ax,span.ay,span.bx,span.by,span.departure,span.arrival,span.peak})if(!std::isfinite(v))return false;
    if(span.kind==ReplaySpan::Curve){
        for(auto v:{span.curve.origin,span.curve.a,span.curve.b,span.curve.c,span.curve.d})
            if(!std::isfinite(v.x)||!std::isfinite(v.y)||std::abs(v.x)>1e100||std::abs(v.y)>1e100)return false;
        if(!std::isfinite(span.curve.linear_error_bound()))return false;
    }
    uint32_t count=0;SpanBounds bounds{};
    if(!span.chords([&](float ax,float ay,float bx,float by,float a,float b){
        ChordInstance chord{};if(count>packet.vertices.count||packet.vertices.count-count<6||!describeChord(ax,ay,bx,by,a,b,dx,dy,chord,bounds)||!emit(chord))return false;
        count+=6;return true;
    }))return false;
    SpanBounds analytic{};
    return count==packet.vertices.count&&document::spanBounds(span,dx,dy,analytic)&&encloses(packet.box,join(bounds,analytic));
}
// No externally visible prefix: even a late invalid span leaves out untouched.
struct InstancePacket {std::array<ChordInstance,98> chords{};uint32_t count=0;};
inline bool materializeInstances(const Packet& packet,double dx,double dy,InstancePacket& out){
    InstancePacket staged{};
    if(!visitInstances(packet,dx,dy,[&](const ChordInstance& c){if(staged.count==staged.chords.size())return false;staged.chords[staged.count++]=c;return true;}))return false;
    out=staged;return true;
}
template<size_t N> inline bool materialize(const Packet& packet,double dx,double dy,VertexPacketOf<N>& out){
    if(packet.vertices.count>N)return false;
    VertexPacketOf<N> staged{};
    static constexpr std::array<std::array<float,2>,6> corners{{{0,-1},{1,-1},{1,1},{0,-1},{1,1},{0,1}}};
    if(!visitInstances(packet,dx,dy,[&](const ChordInstance& c){
        if(staged.count+6>N)return false;
        for(auto corner:corners)staged.vertices[staged.count++]={c.x,c.y,corner[0],corner[1],c.len,c.radius,c.endRadius,c.dirX,c.dirY};
        return true;
    }))return false;
    out=staged;return true;
}
// Very short records do not benefit from a 32 KiB minimum sidecar. A
// single request-owned packet set is produced privately from the same
// verified canonical replay; longer records retain persistent direct seek.
constexpr uint32_t inlineSampleLimit=8;
struct InlinePackets {std::array<Packet,inlineSampleLimit+1> packets{};uint32_t count=0;};
template<class Stop,class Read> void replayInline(const VerifiedSource& source,Stats& stats,Stop& stop,Read& read,InlinePackets& out){
    document::Brush brush;double dx=0,dy=0;
    demand(source.valid()&&source.samples<=inlineSampleLimit&&document::wire::readHeader(source.header,brush,dx,dy));
    struct Sink {
        Stop& stop;double dx,dy;InlinePackets staged{};uint32_t vertex=0;document::SourceDigest mesh;
        static bool emit(void* ptr,const ReplaySpan& s){auto& self=*static_cast<Sink*>(ptr);
            if(s.kind!=ReplaySpan::Curve&&s.kind!=ReplaySpan::Terminal)return true;
            stopped(self.stop());demand(s.ordinal==self.staged.count&&self.staged.count<self.staged.packets.size());
            Packet a{};a.span=s;a.vertices.first=self.vertex;
            if(!s.chords([&](float ax,float ay,float bx,float by,float r0,float r1){
                V1Chord chord{};if(self.vertex>maxVertices-6||!chordVertices(ax,ay,bx,by,r0,r1,self.dx,self.dy,chord,a.box))return false;
                self.mesh.update(std::span(reinterpret_cast<const uint8_t*>(chord.data()),sizeof(chord)));self.vertex+=6;return true;
            }))return false;
            SpanBounds analytic{};if(!document::spanBounds(s,self.dx,self.dy,analytic))return false;
            a.box=join(a.box,analytic);a.vertices.count=self.vertex-a.vertices.first;
            demand(valid(a.box)&&a.vertices.count&&a.vertices.count<=6*98);
            self.staged.packets[self.staged.count++]=a;return true;
        }
    } sink{stop,dx,dy,{},0,{}};
    replayVerified(source,stats,stop,read,&sink,Sink::emit);
    demand(sink.staged.count&&sink.staged.packets[sink.staged.count-1].span.kind==ReplaySpan::Terminal&&
        (source.key.mesh==Digest{}||sink.mesh.finish()==source.key.mesh));
    stopped(stop());out=sink.staged;
}
template<class Stop> void directInline(const InlinePackets& in,uint32_t first,uint32_t count,Stop& stop,PacketRange& out){
    demand(count&&count<=in.packets.size()&&in.count<=in.packets.size()&&first<=in.count&&count<=in.count-first);
    PacketRange staged{};for(uint32_t i=0;i<count;++i){stopped(stop());demand(in.packets[first+i].span.ordinal==first+i);staged.packets[i]=in.packets[first+i];}
    staged.count=count;stopped(stop());out=staged;
}
// A verified-source build produces the mesh digest instead of depending on
// a resident mesh. The slot identity intentionally excludes mesh digest.
template<class Stop,class Admit,class Read> Manifest buildVerified(File& f,const VerifiedSource& source,Stats& stats,Stop& stop,Admit& admit,Read& read){
    document::Brush brush;double dx=0,dy=0;demand(source.valid()&&document::wire::readHeader(source.header,brush,dx,dy));
    document::SourceDigest mesh;
    auto match=[&](uint32_t,float ax,float ay,float bx,float by,float a,float b,SpanBounds& bounds){
        V1Chord chord{};if(!chordVertices(ax,ay,bx,by,a,b,dx,dy,chord,bounds))return false;
        static_assert(std::endian::native==std::endian::little);
        mesh.update(std::span(reinterpret_cast<const uint8_t*>(chord.data()),sizeof(chord)));return true;
    };
    auto finish=[&](Manifest& m){m.key.mesh=mesh.finish();if(source.key.mesh!=Digest{})demand(m.key.mesh==source.key.mesh);};
    return buildChunks(f,source,0,stats,stop,match,admit,read,finish);
}
}
