#pragma once
// Bounded wire handoff from the revision-pinned span worker to the v1 renderer.
// The caller must bind this batch to a matching document/view/scene/context
// stamp and a COMPLETE query. This is not a visibility-completeness oracle.
#include "tablet/v1_span_vertices.hpp"
#include <atomic>
#include <memory>
#include <new>
namespace engine::tablet::spans {
constexpr size_t batchHeader=24,groupBytes=160,maxGroups=128,maxPackets=512;
constexpr uint32_t batchMagic=0x31565049;
// A complete request is limited by actual vertices, not an unrelated packet
// count. Every validated packet has at least one six-vertex chord.
constexpr size_t reviewVertexBytes=8ull<<20;
constexpr size_t completePackets=reviewVertexBytes/sizeof(V1Chord),completeGroups=completePackets;
// Explicit-ID diagnostic edit port only; spatial erase uses byte-derived selection credit.
constexpr size_t eraseGroupLimit=4096;
constexpr size_t completeWireBytes=batchHeader+completeGroups*groupBytes+completePackets*packetBytes;
constexpr size_t compactPackets=40960;
constexpr size_t compactWireBytes=batchHeader+compactPackets*(groupBytes+packetBytes);
constexpr size_t viewportWireBytes=std::max(completeWireBytes,compactWireBytes);
constexpr size_t compactIndexChords=4096;
inline constexpr auto compactIndices=[]{
    std::array<uint16_t,compactIndexChords*6> out{};
    for(size_t i=0;i<compactIndexChords;++i)
        for(size_t j=0;j<6;++j)out[i*6+j]=uint16_t(i*4+compactTriangles[j]);
    return out;
}();
static_assert(compactPackets*sizeof(CompactChord)+sizeof(compactIndices)<=reviewVertexBytes);
static_assert(completePackets==38836); // Java wire contract
// One Java array and one native copy, leaving headroom within the existing
// 32 MiB writer/JNI/SQLite staging reservation (not a physical JVM bound).
static_assert(2*viewportWireBytes<(26ull<<20));
struct BatchStroke {
    document::Id id=0;
    spatial::Box box{};
    uint32_t firstVertex=0,count=0;
    std::array<float,4> rgba{};
};
static_assert(sizeof(BatchStroke)==48);
// Shared reservation for the actual vector allocations in decode, ready,
// claimed, active and retired viewport state. Count allocated capacity, not
// logical size; release only after deallocation. Other lanes retain their
// independent reservations (wire, JNI/Java, live ink, driver allocations).
constexpr size_t viewportAllocationLimit=16ull<<20;
inline std::atomic<size_t> viewportAllocated{0},viewportAllocationHigh{0};
template<class T> struct ViewportAllocator {
    using value_type=T;
    using is_always_equal=std::true_type;
    ViewportAllocator() noexcept=default;
    template<class U> ViewportAllocator(const ViewportAllocator<U>&) noexcept {}
    [[nodiscard]] T* allocate(size_t count){
        if(count>viewportAllocationLimit/sizeof(T))throw std::bad_alloc{};
        const size_t bytes=count*sizeof(T);auto old=viewportAllocated.load();
        do {if(bytes>viewportAllocationLimit-old)throw std::bad_alloc{};}
        while(!viewportAllocated.compare_exchange_weak(old,old+bytes));
        auto high=viewportAllocationHigh.load();
        while(high<old+bytes&&!viewportAllocationHigh.compare_exchange_weak(high,old+bytes)){}
        try{return std::allocator<T>{}.allocate(count);}
        catch(...){viewportAllocated.fetch_sub(bytes);throw;}
    }
    void deallocate(T* p,size_t count) noexcept {
        std::allocator<T>{}.deallocate(p,count);viewportAllocated.fetch_sub(count*sizeof(T));
    }
    template<class U> bool operator==(const ViewportAllocator<U>&) const noexcept{return true;}
};
template<class T> using ViewportVector=std::vector<T,ViewportAllocator<T>>;
// Paint-order runs are assembled once by the worker. Each run fits both
// the shared 16-bit index window and the bounded uniform palette. Deduplicate
// identical colors only within a run; never reorder geometry. A palette slot
// is exact integer metadata, not interpolated brush color.
struct CompactPaintRun {
    uint32_t first=0,count=0,used=0;
    std::array<std::array<float,4>,compactPaletteSlots> palette{};
};
inline uint8_t appendCompactPaint(ViewportVector<CompactPaintRun>& runs,uint32_t ordinal,const std::array<float,4>& rgba) {
    if(!runs.empty()){
        auto& run=runs.back();
        if(run.count<compactIndexChords){
            for(uint32_t j=0;j<run.used;++j)if(run.palette[j]==rgba){++run.count;return uint8_t(j);}
            if(run.used<compactPaletteSlots){auto slot=run.used++;run.palette[slot]=rgba;++run.count;return uint8_t(slot);}
        }
    }
    runs.emplace_back();auto& run=runs.back();run.first=ordinal;run.count=run.used=1;run.palette[0]=rgba;return 0;
}
struct ViewportBatch {
    ViewportVector<BatchStroke> strokes;
    size_t strokeCount=0;ViewportVector<V1Vertex> vertices;
    document::Revision revision=0;
    bool compact=false;
    ViewportVector<CompactChord> chords;
    ViewportVector<CompactPaintRun> paintRuns;
};
// A whole batch is staged privately. Never expose a prefix after a malformed
// late packet or capacity/cancellation failure. Validate before allocation.
template<class Stop> ViewportBatch decodeViewportBatch(std::span<const uint8_t> bytes,document::Revision revision,spatial::Window window,Stop& stop){
    demand(bytes.size()>=batchHeader&&window.valid()&&revision>=0);Reader r{bytes.data()};
    demand(r.get<uint32_t>()==batchMagic);auto version=r.get<uint32_t>();demand(version==1||version==2||version==3);
    auto groups=r.get<uint32_t>(),packets=r.get<uint32_t>();
    demand(groups<=(version==1?maxGroups:version==2?completeGroups:compactPackets)&&
           packets<=(version==1?maxPackets:version==2?completePackets:compactPackets)&&
           groups<=packets&&r.get<int64_t>()==revision&&bytes.size()==batchHeader+groups*groupBytes+packets*packetBytes);
    ViewportBatch out{};out.revision=revision;out.compact=version==3;size_t total=0,seen=0;
    if(out.compact)demand(groups==packets);
    // Verification state is needed only for the currently contiguous stroke.
    // Keep the exact header, digest, revisions and ordinal/vertex boundaries
    // on the decoder stack; never retain them in each GPU draw descriptor.
    struct Identity {document::Revision content=0,geometry=0;document::wire::Header header{};Digest digest{};uint32_t ordinalEnd=0,vertexEnd=0;} previous;
    out.strokes.reserve(groups);
    for(uint32_t i=0;i<groups;++i){stopped(stop());demand(size_t(bytes.data()+bytes.size()-r.p)>=groupBytes);
        auto id=r.get<int64_t>(),content=r.get<int64_t>(),geometry=r.get<int64_t>();auto first=r.get<uint32_t>(),count=r.get<uint32_t>();
        spatial::Box box{r.get<float>(),r.get<float>(),r.get<float>(),r.get<float>()};auto header=r.bytes<80>();auto digest=r.bytes<32>();
        document::Brush brush{};double dx=0,dy=0;
        demand(id>0&&geometry>0&&content>=geometry&&content<=revision&&count&&count<=capacity&&first<=maxSpans-count&&box.valid()&&window.hits(box)&&count<=packets-seen&&size_t(bytes.data()+bytes.size()-r.p)>=size_t(count)*packetBytes&&document::wire::readHeader(header,brush,dx,dy));
        if(out.compact)demand(count==1&&(!out.strokeCount||out.strokes.back().id!=id));
        if(!out.strokeCount||out.strokes.back().id!=id){
            out.strokes.emplace_back();++out.strokeCount;auto& s=out.strokes.back();s.id=id;s.box=box;s.firstVertex=uint32_t(total);s.rgba=brush.rgba;
            previous={content,geometry,header,digest,0,0};
        }
        auto& s=out.strokes.back();demand(previous.content==content&&previous.geometry==geometry&&previous.header==header&&previous.digest==digest&&first>=previous.ordinalEnd);
        bool contiguous=s.count&&first==previous.ordinalEnd;s.box=spatial::cover(s.box,box);
        for(uint32_t j=0;j<count;++j){stopped(stop());auto p=getPacket(r.p);demand(p.span.ordinal==first+j&&p.span.radiusWorld==brush.radiusWorld&&encloses(SpanBounds{box.minX,box.minY,box.maxX,box.maxY},p.box)&&(!s.count||p.vertices.first>=previous.vertexEnd)&&(!contiguous||p.vertices.first==previous.vertexEnd));
            if(out.compact)demand(p.vertices.count==6);
            else if(p.vertices.count>reviewVertexBytes/sizeof(V1Vertex)-total)throw Failure::Capacity;
            ++seen;r.p+=packetBytes;total+=p.vertices.count;s.count+=p.vertices.count;previous.vertexEnd=p.vertices.first+p.vertices.count;contiguous=true;
        }
        previous.ordinalEnd=first+count;
    }
    demand(seen==packets&&r.p==bytes.data()+bytes.size());
    // Detect a repeated stroke in separate paint-order runs. Free temporary
    // IDs before allocating vertices. The immutable wire is read a second
    // time instead of allocating one pointer/translation tuple per packet.
    {
        ViewportVector<document::Id> ids;ids.reserve(out.strokeCount);for(const auto& s:out.strokes)ids.push_back(s.id);
        std::sort(ids.begin(),ids.end());demand(std::adjacent_find(ids.begin(),ids.end())==ids.end());
    }
    if(out.compact){
        out.chords.resize(groups);
        // Every nonterminal run contains at least 64 strokes. Reserve once.
        out.paintRuns.reserve((groups+compactPaletteSlots-1)/compactPaletteSlots);
    }else out.vertices.resize(total);
    size_t at=0;r.p=bytes.data()+batchHeader;
    for(uint32_t i=0;i<groups;++i){
        stopped(stop());r.p+=28;auto count=r.get<uint32_t>();r.p+=16;
        const auto header=r.bytes<80>();r.p+=32;
        document::Brush brush{};double dx=0,dy=0;demand(document::wire::readHeader(header,brush,dx,dy));
        for(uint32_t j=0;j<count;++j){stopped(stop());auto p=getPacket(r.p);r.p+=packetBytes;
            if(out.compact){
                SingleChordPacket v{};demand(materialize(p,dx,dy,v)&&v.count==6&&v.count<=total-at);
                out.chords[i]=compactChord(v.vertices.data(),appendCompactPaint(out.paintRuns,i,brush.rgba));at+=v.count;
            }else {
                VertexPacket v{};demand(materialize(p,dx,dy,v)&&v.count<=total-at);
                std::copy_n(v.vertices.begin(),v.count,out.vertices.begin()+at);at+=v.count;
            }
        }
    }
    demand(r.p==bytes.data()+bytes.size());
    stopped(stop());demand(at==total);return out;
}
// Continuation proof for a trusted ordered catalog stream. Within each page
// the ordinary decoder validates all packets. Across pages we additionally
// check the exact identity and monotone extents of a split stroke. Global
// paint order/unique stroke runs are attested by the audited catalog cursor,
// NOT inferred from arbitrary caller-provided wire pages.
struct OrderedBoundary {
    document::Id id=0;
    document::Revision content=0,geometry=0;
    document::wire::Header header{};Digest digest{};
    uint32_t ordinalEnd=0,vertexEnd=0;
};
template<class Stop> ViewportBatch decodeOrderedViewportPage(std::span<const uint8_t> bytes,document::Revision revision,spatial::Window window,OrderedBoundary& boundary,Stop& stop){
    auto decoded=decodeViewportBatch(bytes,revision,window,stop);
    demand(bytes.size()>=batchHeader);Reader r{bytes.data()};demand(r.get<uint32_t>()==batchMagic&&r.get<uint32_t>()==1);
    const auto groups=r.get<uint32_t>();(void)r.get<uint32_t>();(void)r.get<int64_t>();demand(groups>0);
    OrderedBoundary next=boundary;
    for(uint32_t i=0;i<groups;++i){
        stopped(stop());OrderedBoundary row{};row.id=r.get<int64_t>();row.content=r.get<int64_t>();row.geometry=r.get<int64_t>();
        const auto first=r.get<uint32_t>(),count=r.get<uint32_t>();r.p+=16;row.header=r.bytes<80>();row.digest=r.bytes<32>();
        const auto p=getPacket(r.p);const auto last=getPacket(r.p+size_t(count-1)*packetBytes);r.p+=size_t(count)*packetBytes;
        if(next.id==row.id){
            demand(next.content==row.content&&next.geometry==row.geometry&&next.header==row.header&&next.digest==row.digest&&
                   first>=next.ordinalEnd&&p.vertices.first>=next.vertexEnd&&
                   (first!=next.ordinalEnd||p.vertices.first==next.vertexEnd));
        }
        row.ordinalEnd=first+count;row.vertexEnd=last.vertices.first+last.vertices.count;next=row;
    }
    stopped(stop());demand(r.p==bytes.data()+bytes.size());boundary=next;return decoded;
}

}
