// Experimental storage-worker port; no renderer or live document state is owned here.
#include "tablet/global_span_catalog.hpp"
#include "tablet/native_page_backing.hpp"
#include "tablet/span_cache.hpp"
#include "tablet/vector_scene.hpp"
#include "tablet/viewport_exchange.hpp"
#include "document/paged_document.hpp"
#include "tablet/paged_live_port.hpp"
#include "document/change_wire.hpp"
#include "document/eraser.hpp"
#include <jni.h>
#include <mutex>
#include <thread>
#include <stdexcept>
namespace {
using namespace engine;
using namespace tablet;
using namespace spans;
using spatial::GenerationIdentity;
constexpr size_t metadataBytes=156;
// Production v3 is the same wire layout, with one six-vertex chord per
// stroke. Keep the explicit v2 diagnostic byte-array envelope unchanged.
static_assert(compactWireBytes+batchHeader+maxGroups*groupBytes+maxPackets*packetBytes<(16ull<<20));
void require(bool b){demand(b);}
struct Root {document::Uuid doc;int64_t revision,ceiling,head,tail,count;};
document::Uuid uuid(jlong hi,jlong lo){document::Uuid b{};for(size_t i=0;i<8;++i){b[7-i]=uint64_t(hi)>>(8*i);b[15-i]=uint64_t(lo)>>(8*i);}return b;}
struct Local {
    JNIEnv* e;jobject ref;
    ~Local(){if(ref)e->DeleteLocalRef(ref);}
    Local(const Local&)=delete;Local& operator=(const Local&)=delete;
    Local(JNIEnv* env,jobject r):e(env),ref(r){}
};
struct Record {VerifiedSource source;int64_t prev,next,content;};
struct Input {
    JNIEnv* e;jobject source;
    jmethodID rewindId,nextId,selectId,chunkId,stopId;
    Input(JNIEnv* e_,jobject s):e(e_),source(s){require(s);Local c(e,e->GetObjectClass(s));check();auto cl=static_cast<jclass>(c.ref);
        rewindId=method(cl,"rewind","()V");nextId=method(cl,"nextMetadata","()[B");selectId=method(cl,"selectMetadata","(J)[B");chunkId=method(cl,"chunk","(I)[B");stopId=method(cl,"cancelled","()Z");}
    void check(){require(!e->ExceptionCheck());}
    jmethodID method(jclass c,const char* n,const char* sig){auto m=e->GetMethodID(c,n,sig);check();require(m);return m;}
    bool stop(){check();auto b=e->CallBooleanMethod(source,stopId);check();return b==JNI_TRUE;}
    void rewind(){check();e->CallVoidMethod(source,rewindId);check();}
    std::optional<std::array<uint8_t,metadataBytes>> metadata(std::optional<int64_t> id={}){
        check();Local a(e,id?e->CallObjectMethod(source,selectId,jlong(*id)):e->CallObjectMethod(source,nextId));check();if(!a.ref)return {};
        auto ar=static_cast<jbyteArray>(a.ref);require(e->GetArrayLength(ar)==metadataBytes);std::array<uint8_t,metadataBytes> b{};
        e->GetByteArrayRegion(ar,0,b.size(),reinterpret_cast<jbyte*>(b.data()));check();return b;
    }
    // One JNI array per canonical SQLite chunk. No pin or local ref survives a read.
    size_t chunk(int ordinal,std::span<uint8_t> dst){check();Local a(e,e->CallObjectMethod(source,chunkId,jint(ordinal)));check();if(!a.ref)return 0;
        auto ar=static_cast<jbyteArray>(a.ref);auto n=e->GetArrayLength(ar);require(n>0&&size_t(n)<=dst.size());e->GetByteArrayRegion(ar,0,n,reinterpret_cast<jbyte*>(dst.data()));check();return size_t(n);}
};
Record decode(const Root& root,const std::array<uint8_t,metadataBytes>& bytes){Reader r{bytes.data()};Record v{};
    v.source.key.doc=root.doc;v.source.key.id=r.get<int64_t>();v.prev=r.get<int64_t>();v.next=r.get<int64_t>();v.content=r.get<int64_t>();v.source.key.geometry=r.get<int64_t>();
    v.source.samples=r.get<uint32_t>();v.source.header=r.bytes<80>();v.source.key.digest=r.bytes<32>();v.source.durable=root.revision;
    const auto id=v.source.key.id;require(id>0&&id<=root.ceiling&&v.prev>=0&&v.prev<=root.ceiling&&v.next>=0&&v.next<=root.ceiling&&v.prev!=id&&v.next!=id&&
        v.content>=v.source.key.geometry&&v.content<=root.revision&&v.source.valid());return v;
}
struct Chunks {
    Input& in;size_t remaining;int ordinal=0;size_t pos=0,used=0;bool eof=false;
    std::array<uint8_t,document::wire::chunkSamples*document::wire::sampleBytes> data{};
    size_t operator()(std::span<uint8_t> dst){stopped(in.stop());if(pos==used){if(eof)return 0;
        used=in.chunk(ordinal++,data);pos=0;require(used==std::min(remaining,data.size()));if(!used){eof=true;return 0;}remaining-=used;}
        auto n=std::min(dst.size(),used-pos);std::copy_n(data.begin()+pos,n,dst.begin());pos+=n;return n;}
};
void validRoot(const Root& root){require(root.revision>=0&&root.ceiling>=0&&root.count>=0&&root.count<=root.ceiling&&
    (root.count==0?(root.head==0&&root.tail==0):(root.head>0&&root.tail>0&&root.head<=root.ceiling&&root.tail<=root.ceiling)));}
// Domain-separated multiset fingerprint of full linked metadata, including
// both neighbor IDs, content/geometry, exact source header and raw digest.
// This permits bounded link edits. Cold open still validates the complete
// canonical chain and independent ordered catalog proof. Not authentication.
struct SourceFingerprint {
    Digest sum{};int64_t count=0;
    void change(const std::array<uint8_t,metadataBytes>& row,bool add){
        document::SourceDigest h;h.update(row);auto d=h.finish();unsigned carry=add?0:1;
        for(size_t i=0;i<d.size();++i){unsigned v=unsigned(sum[i])+(add?unsigned(d[i]):unsigned(uint8_t(~d[i])))+carry;sum[i]=uint8_t(v);carry=v>>8;}
        if(add){require(count<INT64_MAX);++count;}else{require(count>0);--count;}
    }
    Digest identity(const Root& root)const{require(count==root.count);document::SourceDigest h;
        constexpr std::array<uint8_t,8> domain{'I','P','S','R','C','E','0','1'};
        h.update(domain);h.update(root.doc);std::array<uint8_t,32> bytes{};Writer w{bytes.data()};w.put(root.revision);w.put(root.head);w.put(root.tail);w.put(root.count);h.update(bytes);h.update(sum);return h.finish();}
};
struct WalkResult {Digest ordered;SourceFingerprint fingerprint;};
template<class Consume> WalkResult walk(Input& in,const Root& root,Consume&& consume){
    validRoot(root);document::SourceDigest hash;SourceFingerprint fingerprint;
    in.rewind();int64_t id=root.head,prev=0;
    for(int64_t i=0;i<root.count;++i){stopped(in.stop());auto b=in.metadata();require(bool(b));auto record=decode(root,*b);require(record.source.key.id==id&&record.prev==prev);
        hash.update(*b);fingerprint.change(*b,true);Chunks chunks{in,size_t(record.source.samples)*document::wire::sampleBytes};consume(record,chunks);prev=id;id=record.next;
    }
    stopped(in.stop());require(id==0&&prev==root.tail&&!in.metadata());return {hash.finish(),fingerprint};
}
// Cache hits do not refit the curve. Still verify the complete targeted raw
// record and its sample domains under the pinned canonical transaction.
void verifyRaw(const VerifiedSource& source,Chunks& read,Stats& stats){document::SourceDigest hash;hash.update(source.header);
    std::array<uint8_t,64*document::wire::sampleBytes> raw{};std::array<input::RawInputPoint,64> points{};size_t left=source.samples;double previous=-1;
    while(left){auto n=read(raw);require(n&&n%document::wire::sampleBytes==0);auto count=n/document::wire::sampleBytes;require(count<=left);
        auto p=std::span(points).first(count);auto bytes=std::span(raw).first(n);require(document::wire::readSamples(bytes,previous,p));previous=p.back().timestamp;hash.update(bytes);left-=count;stats.hashSamples+=count;}
    require(read(raw)==0&&hash.finish()==source.key.digest);
}
// The eraser uses the existing v1 swept-pressure-disc and exposed-centerline
// rules, not a bbox hit approximation. These are review-path limits, never
// an excuse to accept a truncated selection. All selection is private until
// the caller can stage the entire canonical edit under its pinned revision.
class EraserSweep {
    std::span<const double> points_;
    double tolerance_;
    std::vector<std::map<double,double>> covered_;
    size_t intervals_=0,work_=0;
public:
    static constexpr size_t workLimit=8u<<20,intervalLimit=65536;
    spatial::Window window{};
    EraserSweep(std::span<const double> points,double tolerance):points_(points),tolerance_(tolerance) {
        constexpr double domain=std::numeric_limits<float>::max()/1024.;
        require(points.size()>=2&&points.size()<=8192&&points.size()%2==0&&tolerance>=0&&tolerance<=domain);
        for(double value:points)require(std::isfinite(value)&&std::abs(value)<=domain);
        double left=points[0],right=left,top=points[1],bottom=top;
        for(size_t i=0;i<points.size();i+=2){left=std::min(left,points[i]);right=std::max(right,points[i]);top=std::min(top,points[i+1]);bottom=std::max(bottom,points[i+1]);}
        constexpr double inf=std::numeric_limits<double>::infinity();
        window={std::nextafter(left-tolerance,-inf),std::nextafter(top-tolerance,-inf),std::nextafter(right+tolerance,inf),std::nextafter(bottom+tolerance,inf)};
        require(window.valid());covered_.resize(points.size()/2);
    }
    bool complete()const noexcept {
        for(size_t i=points_.size()>2?1:0;i<covered_.size();++i){
            const auto& c=covered_[i];if(c.size()!=1||c.begin()->first!=0||c.begin()->second!=1)return false;
        }
        return true;
    }
    template<class Stop> bool chord(const V1Vertex& v,Stop& stop){
        // These expressions deliberately match native_bridge.cpp::hit,
        // including the float endpoint arithmetic after translation.
        core::Vec2 p{v.x,v.y},q{v.x+v.len*v.dirX,v.y+v.len*v.dirY};bool exposed=false;
        for(size_t i=points_.size()>2?2:0;i<points_.size();i+=2){
            if(work_==workLimit)throw Failure::Capacity;
            if((++work_&255)==0)stopped(stop());
            auto& cover=covered_[i/2];if(cover.size()==1&&cover.begin()->first==0&&cover.begin()->second==1)continue;
            const size_t a=i?i-2:0;core::Vec2 start{points_[a],points_[a+1]},end{points_[i],points_[i+1]};
            const size_t before=cover.size();exposed|=document::expose(cover,document::clipInk(start,end,p,q,v.radius+tolerance_,v.endRadius+tolerance_));
            intervals_=intervals_-before+cover.size();if(intervals_>intervalLimit)throw Failure::Capacity;
        }
        return exposed;
    }
};
struct Session {
    spatial::Stats indexStats;Stats spanStats;std::optional<spatial::NativePageBacking> backing;std::optional<GlobalCatalog> catalog;Cache cache;
    std::string directory;
    GenerationIdentity identity{};SourceFingerprint fingerprint;Root root;std::thread::id owner=std::this_thread::get_id();
    // Only one verified stroke is leased across page boundaries, and only
    // within completeViewport's synchronous, pinned source transaction.
    struct RecordLease {Record record;std::optional<Cache::Ready> ready;InlinePackets inlinePackets{};double dx=0,dy=0;};
    uint64_t inlineReplays=0;
    template<class Stop> void readLease(RecordLease& lease,uint32_t first,uint32_t count,Stop& stop,PacketRange& out){
        if(lease.ready)directAtomic(lease.ready->file,lease.ready->manifest,first,count,spanStats,stop,out);
        else directInline(lease.inlinePackets,first,count,stop,out);
    }
    struct Cursor {GlobalCatalog::QueryRows rows;size_t pos=0,vertices=0;int64_t serial=0;std::optional<RecordLease> lease;
        std::optional<GlobalCatalog::OrderedCursor> ordered;};
    static constexpr size_t orderedRows=8192,orderedPackets=128;
    static_assert(orderedPackets*sizeof(VertexPacket::vertices)<=reviewVertexBytes);
    std::optional<Cursor> cursor;int64_t cursorSerial=0;
    std::optional<ViewportTicket> orderedTicket;OrderedBoundary orderedBoundary{};uint64_t orderedRange=0;
    // One worker-owned, immutable complete wire. It is not a published
    // exchange candidate until Java has ended the pinned SQL transaction.
    // Native owns exactly one allocation; no document-sized Java byte array
    // or second JNI wire copy on this production path.
    struct StagedWire {ViewportTicket ticket;spatial::Window window;std::unique_ptr<uint8_t[]> bytes;size_t size=0;bool ordered=false,terminal=false;uint64_t range=0;};
    std::optional<StagedWire> stagedWire;size_t wirePeak=0;uint64_t wireBuilds=0;

    explicit Session(const char* dir,Root r):cache(spanStats,pagedCacheBudget,true),directory(dir),root(r){}
    void prepare(Input& in,bool reopen=false){auto stop=[&]{return in.stop();};CatalogProof proof{};auto group=[&](const Group& g){proof.group(g);};
        // Reopen: audit linked metadata and a previously validated catalog.
        // Unread raw records are not certified. Verify them before consumption.
        identity.document=root.doc;identity.revision=root.revision;
        if(reopen){
            auto metadata=walk(in,root,[](const Record&,Chunks&){});
            fingerprint=metadata.fingerprint;identity.source=fingerprint.identity(root);
            stopped(stop());
            try {
                // Do not discard a corrupt journal on metadata alone.
                backing.emplace(directory.c_str(),0,nullptr,nullptr,false);
                catalog.emplace(indexStats,*backing,nullptr,spatial::ramLimit,backing->limit());
                if(catalog->open(identity,stop)){stopped(stop());require(cache.init(directory.c_str(),false,false));return;}
            } catch(spatial::Failure f) {
                if(f!=spatial::Failure::Invalid&&f!=spatial::Failure::Capacity)throw;
            }
            catalog.reset();backing.reset();stopped(stop());
        }
        auto canonical=walk(in,root,[&](const Record& r,Chunks& chunks){auto total=verifiedGroups(r.source,spanStats,stop,chunks,group);proof.stroke(r.source.key.id,total);});
        fingerprint=canonical.fingerprint;identity.source=fingerprint.identity(root);
        // No derived file is modified before the complete authoritative
        // chain and sample digests have been validated. The backing may
        // then repair a corrupt derived journal under its exclusive lock.
        stopped(stop());backing.emplace(directory.c_str(),0,nullptr,nullptr,true);
        catalog.emplace(indexStats,*backing,nullptr,spatial::ramLimit,backing->limit());require(cache.init(directory.c_str(),false,false));
        stopped(stop());if(catalog->open(identity,stop,&proof))return;
        stopped(stop());auto enumerate=[&](auto emit){auto digest=walk(in,root,[&](const Record& r,Chunks& chunks){
            emit(r.source.key.id,r.source.key.geometry,[&](auto group){return verifiedGroups(r.source,spanStats,stop,chunks,group);});});return digest.ordered==canonical.ordered&&digest.fingerprint.identity(root)==identity.source;};
        const auto quota=backing->quotaRefusals;
        if(!catalog->rebuild(identity,size_t(root.count),stop,enumerate)){
            stopped(stop());
            // The full source has already been independently validated above.
            // Retry only a combined backing/journal quota failure, not bad
            // input, cancellation, general I/O or an index-RAM refusal.
            if(backing->quotaRefusals==quota||!backing->discardDerived())throw Failure::Invalid;
            stopped(stop());require(catalog->rebuild(identity,size_t(root.count),stop,enumerate));
        }
        stopped(stop());require(catalog->open(identity,stop,&proof));stopped(stop());
    }
    // The canonical worker captures each touched row BEFORE its first SQL
    // mutation and captures its old geometry before removal. After canonical
    // commit, only final touched rows are read. Failure never advances root.
    struct EditRow {
        int64_t id=0;std::optional<std::array<uint8_t,metadataBytes>> before,after;
        bool geometry=false,inserted=false;
        size_t oldFirst=0,oldCount=0,newFirst=0,newCount=0;uint32_t oldTotal=0,newTotal=0;
    };
    struct EditStage {
        static constexpr size_t limit=3*spatial::overlayLimit+2;
        std::array<EditRow,limit> rows{};size_t used=0;
        std::array<Group,spatial::overlayLimit> groups{};size_t groupCount=0;
        EditRow* find(int64_t id){for(size_t i=0;i<used;++i)if(rows[i].id==id)return &rows[i];return nullptr;}
        void append(const Group& g){if(groupCount==groups.size())throw Failure::Capacity;groups[groupCount++]=g;}
    };
    std::unique_ptr<EditStage> edit;
    void dropOrdered(bool cancel=false) noexcept {
        if(!orderedTicket)return;
        if(cancel)streamedViewportExchange().cancelIfCurrent(*orderedTicket);
        if(stagedWire&&stagedWire->ordered)stagedWire.reset();
        cursor.reset();orderedTicket.reset();orderedBoundary={};orderedRange=0;
    }
    void collectOrdered() noexcept {
        if(orderedTicket&&!streamedViewportExchange().current(*orderedTicket))dropOrdered();
    }
    void startEdit(){dropOrdered(true);streamedViewportExchange().cancelOrdered();require(!cursor&&!stagedWire&&!edit&&catalog->ready()&&root.revision<INT64_MAX);edit=std::make_unique<EditStage>();}
    static bool samePayload(const std::array<uint8_t,metadataBytes>& a,const std::array<uint8_t,metadataBytes>& b){
        return std::equal(a.begin()+24,a.end(),b.begin()+24); // exclude ID and links
    }
    void captureEdit(Input& in,int64_t id,bool geometry){
        require(bool(edit)&&id>0);auto stop=[&]{return in.stop();};stopped(stop());auto& e=*edit;auto* row=e.find(id);
        if(!row){if(e.used==e.rows.size())throw Failure::Capacity;row=&e.rows[e.used++];row->id=id;row->before=in.metadata(id);
            if(row->before)require(decode(root,*row->before).source.key.id==id);}
        if(!geometry||row->geometry)return;
        row->geometry=true;if(!row->before)return;
        auto selected=in.metadata(id);require(selected&&samePayload(*row->before,*selected)&&Reader{selected->data()}.get<int64_t>()==id);
        auto r=decode(root,*row->before);Chunks chunks{in,size_t(r.source.samples)*document::wire::sampleBytes};row->oldFirst=e.groupCount;
        auto append=[&](const Group& g){e.append(g);};row->oldTotal=verifiedGroups(r.source,spanStats,stop,chunks,append);row->oldCount=e.groupCount-row->oldFirst;
    }
    void publishEdit(Input& in,Root next){
        require(bool(edit)&&!cursor&&next.doc==root.doc&&next.revision==root.revision+1&&next.ceiling>=root.ceiling);validRoot(next);
        auto stop=[&]{return in.stop();};auto& e=*edit;auto fp=fingerprint;auto rows=std::span(e.rows).first(e.used);
        // First read all final touched metadata and validate local changes.
        for(auto& r:rows){stopped(stop());r.after=in.metadata(r.id);if(r.before)fp.change(*r.before,false);
            if(r.after){require(decode(next,*r.after).source.key.id==r.id);fp.change(*r.after,true);}
            if(!r.geometry){require(r.before&&r.after&&samePayload(*r.before,*r.after));}
        }
        auto endpoint=[&](int64_t id,bool after)->std::optional<Record>{if(!id)return {};auto* row=e.find(id);require(row);auto& bytes=after?row->after:row->before;require(bool(bytes));return decode(after?next:root,*bytes);};
        for(auto& r:rows){std::optional<Record> old{},now{};
            if(r.before)old.emplace(decode(root,*r.before));
            if(r.after)now.emplace(decode(next,*r.after));
            auto link=[&](bool forward){int64_t before=old?(forward?old->next:old->prev):0,after=now?(forward?now->next:now->prev):0;
                if(before==after&&bool(old)==bool(now))return;
                if(before){auto neighbor=endpoint(before,false);require((forward?neighbor->prev:neighbor->next)==r.id);}
                if(after){auto neighbor=endpoint(after,true);require((forward?neighbor->prev:neighbor->next)==r.id);}
                if(old&&!before)require((forward?root.tail:root.head)==r.id);
                if(now&&!after)require((forward?next.tail:next.head)==r.id);
            };link(true);link(false);
            if(now){require((now->prev==0)==(next.head==r.id)&&(now->next==0)==(next.tail==r.id));}
            if(old){require((old->prev==0)==(root.head==r.id)&&(old->next==0)==(root.tail==r.id));}
        }
        if(root.head!=next.head){if(root.head)(void)endpoint(root.head,false);if(next.head)(void)endpoint(next.head,true);}
        if(root.tail!=next.tail){if(root.tail)(void)endpoint(root.tail,false);if(next.tail)(void)endpoint(next.tail,true);}
        auto afterIdentity=identity;afterIdentity.revision=next.revision;afterIdentity.source=fp.identity(next);
        // Replay only new/changed geometry. Old and new groups share a fixed
        // 256-group transaction cap. No all-document walk or raw retention.
        for(auto& r:rows){if(!r.geometry||!r.after)continue;auto b=in.metadata(r.id);require(b&&*b==*r.after);
            auto value=decode(next,*b);Chunks chunks{in,size_t(value.source.samples)*document::wire::sampleBytes};r.newFirst=e.groupCount;
            auto append=[&](const Group& g){e.append(g);};r.newTotal=verifiedGroups(value.source,spanStats,stop,chunks,append);r.newCount=e.groupCount-r.newFirst;
        }
        auto change=[&](GlobalCatalog::Editor& writer){
            for(auto& r:rows)if(r.geometry&&r.before){auto old=decode(root,*r.before);writer.remove({r.id,old.source.key.geometry,r.oldTotal,std::span(e.groups).subspan(r.oldFirst,r.oldCount)});}
            size_t pending=0;for(auto& r:rows)if(r.geometry&&r.after)++pending;
            while(pending){size_t before=pending;for(auto& r:rows){if(!r.geometry||!r.after||r.inserted)continue;auto value=decode(next,*r.after);
                    if(auto* prev=e.find(value.prev);prev&&prev->geometry&&!prev->inserted){require(bool(prev->after));continue;}
                    stopped(stop());writer.insertAfter(value.prev,{r.id,value.source.key.geometry,r.newTotal,std::span(e.groups).subspan(r.newFirst,r.newCount)});r.inserted=true;--pending;}
                require(pending<before);}
        };
        stopped(stop());require(catalog->edit(identity,afterIdentity,next.tail,stop,change));
        identity=afterIdentity;root=next;fingerprint=fp;edit.reset();
    }
    template<class Stop> void leaseFor(Input& in,const Group& g,std::optional<RecordLease>& lease,Stop& stop){
        if(!lease||lease->record.source.key.id!=g.id){
            lease.reset();auto b=in.metadata(g.id);require(bool(b));auto record=decode(root,*b);auto& source=record.source;
            require(source.key.id==g.id&&source.key.geometry==g.geometry&&(record.prev==0)==(root.head==source.key.id)&&(record.next==0)==(root.tail==source.key.id));
            Chunks chunks{in,size_t(source.samples)*document::wire::sampleBytes};
            std::optional<Cache::Ready> ready;InlinePackets packets{};
            if(source.samples<=inlineSampleLimit){replayInline(source,spanStats,stop,chunks,packets);++inlineReplays;}
            else {ready=cache.lookupVerified(source);if(ready)verifyRaw(source,chunks,spanStats);else ready=cache.createVerified(source,stop,chunks);require(bool(ready));}
            stopped(stop());document::Brush brush;double dx=0,dy=0;require(document::wire::readHeader(source.header,brush,dx,dy));
            lease.emplace(RecordLease{std::move(record),std::move(ready),packets,dx,dy});
        }
    }
    std::vector<uint8_t> encode(Input& in,std::span<const Group> groups,size_t packetLimit,size_t& vertexCount,
                                std::optional<RecordLease>& lease,bool* singleChord=nullptr){auto stop=[&]{return in.stop();};size_t n=groups.size();
        size_t packets=0;for(size_t i=0;i<n;++i){if(groups[i].count>packetLimit-packets)throw Failure::Capacity;packets+=groups[i].count;}
        // Exact fixed upper bound; allocate once, never expose a partial prefix.
        std::vector<uint8_t> output(batchHeader+n*groupBytes+packets*packetBytes);Writer w{output.data()};w.put(batchMagic);w.put(uint32_t(1));w.put(uint32_t(n));w.put(uint32_t(packets));w.put(root.revision);
        size_t i=0;while(i<n){stopped(stop());
            leaseFor(in,groups[i],lease,stop);
            const auto& record=lease->record;const auto& source=record.source;
            do{const auto& g=groups[i];require(g.geometry==source.key.geometry);w.put(g.id);w.put(record.content);w.put(g.geometry);w.put(g.first);w.put(g.count);
                for(float f:{g.box.minX,g.box.minY,g.box.maxX,g.box.maxY})w.put(f);
                w.put(source.header);w.put(source.key.digest);
                PacketRange range{};readLease(*lease,g.first,g.count,stop,range);require(range.count==g.count);
                for(uint32_t j=0;j<range.count;++j){stopped(stop());const auto& p=range.packets[j];VertexPacket vertices{};
                    require(p.span.ordinal==g.first+j&&spans::encloses(g.box,outward(p.box))&&materialize(p,lease->dx,lease->dy,vertices));
                    if(singleChord&&vertices.count!=6)*singleChord=false;
                    constexpr size_t expandedLimit=reviewVertexBytes/sizeof(V1Vertex);
                    if((!singleChord||!*singleChord)&&(vertexCount>expandedLimit||vertices.count>expandedLimit-vertexCount))throw Failure::Capacity;
                    vertexCount+=vertices.count;putPacket(w.p,p);w.p+=packetBytes;}
                ++i;
            }while(i<n&&groups[i].id==source.key.id);
        }
        stopped(stop());require(w.p==output.data()+output.size());return output;
    }
    static void writeVectorGroup(Writer& w,const Group& g,const Record& record){
        w.put(g.id);w.put(record.content);w.put(g.geometry);w.put(g.first);w.put(g.count);
        for(float f:{g.box.minX,g.box.minY,g.box.maxX,g.box.maxY})w.put(f);
        w.put(record.source.header);w.put(record.source.key.digest);
    }
    std::vector<uint8_t> vectorPlan(Input& in,spatial::Window window,size_t credit){
        namespace vs=vectorScene;
        require(!cursor&&!stagedWire&&!edit&&credit&&credit<=vs::maxGroups);
        auto stop=[&]{return in.stop();};auto rows=catalog->queryRows(credit);size_t n=0;
        auto result=catalog->query(identity,window,rows,n,stop);stopped(stop());
        if(result==GlobalCatalog::Result::Overflow)throw Failure::Capacity;
        require(result==GlobalCatalog::Result::Ok);return vectorPlanRows(in,std::span(rows).first(n));
    }
    std::vector<uint8_t> vectorPlanRows(Input& in,std::span<const Group> rows){
        namespace vs=vectorScene;auto stop=[&]{return in.stop();};const size_t n=rows.size();require(n<=vs::maxGroups);uint32_t packets=0;
        for(size_t i=0;i<n;++i)packets+=rows[i].count;
        std::vector<uint8_t> bytes(vs::header+n*vs::group);Writer w{bytes.data()};
        vs::writeHeader(w,vs::planMagic,{uint32_t(n),packets},root.revision,root.doc);
        std::optional<Record> record;
        for(size_t i=0;i<n;++i){stopped(stop());const auto& g=rows[i];
            if(!record||record->source.key.id!=g.id){auto b=in.metadata(g.id);require(bool(b));record=decode(root,*b);}
            require(record->source.key.id==g.id&&record->source.key.geometry==g.geometry&&
                (record->prev==0)==(root.head==g.id)&&(record->next==0)==(root.tail==g.id));
            writeVectorGroup(w,g,*record);
        }
        stopped(stop());require(w.p==bytes.data()+bytes.size());return bytes;
    }
    std::vector<uint8_t> vectorRead(Input& in,std::span<const uint8_t> plan){
        require(!cursor&&!stagedWire&&!edit);std::optional<RecordLease> lease;return vectorReadRows(in,plan,lease);
    }
    std::vector<uint8_t> vectorReadRows(Input& in,std::span<const uint8_t> plan,std::optional<RecordLease>& lease){
        namespace vs=vectorScene;
        auto h=vs::readPlan(plan,root.revision,root.doc);const uint64_t size=vs::header+uint64_t(h.groups)*vs::group+uint64_t(h.packets)*packetBytes;
        if(size>vs::transferBytes)throw Failure::Capacity;
        auto stop=[&]{return in.stop();};std::vector<uint8_t> bytes(size);Writer w{bytes.data()};
        vs::writeHeader(w,vs::dataMagic,h,root.revision,root.doc);Reader r{plan.data()+vs::header};
        uint32_t packets=0;
        for(uint32_t i=0;i<h.groups;++i){stopped(stop());Group g{};
            g.id=r.get<int64_t>();const auto content=r.get<int64_t>();g.geometry=r.get<int64_t>();g.first=r.get<uint32_t>();g.count=r.get<uint32_t>();
            g.box={r.get<float>(),r.get<float>(),r.get<float>(),r.get<float>()};const auto header=r.bytes<80>();const auto digest=r.bytes<32>();
            require(g.valid()&&g.count<=h.packets-packets);leaseFor(in,g,lease,stop);const auto& record=lease->record;
            require(record.content==content&&record.source.key.geometry==g.geometry&&record.source.header==header&&record.source.key.digest==digest);
            writeVectorGroup(w,g,record);PacketRange range{};readLease(*lease,g.first,g.count,stop,range);require(range.count==g.count);
            for(uint32_t j=0;j<range.count;++j){stopped(stop());const auto& packet=range.packets[j];
                require(packet.span.ordinal==g.first+j&&spans::encloses(g.box,outward(packet.box)));
                putPacket(w.p,packet);w.p+=packetBytes;}
            packets+=g.count;
        }
        stopped(stop());require(packets==h.packets&&w.p==bytes.data()+bytes.size());return bytes;
    }
    std::vector<uint8_t> query(Input& in,spatial::Window window,size_t limit,size_t packetLimit){require(!cursor&&!stagedWire&&!edit);auto stop=[&]{return in.stop();};std::array<Group,maxGroups> groups{};size_t n=0;
        auto result=catalog->query(identity,window,std::span(groups).first(limit),n,stop);stopped(stop());if(result==GlobalCatalog::Result::Overflow)throw Failure::Capacity;require(result==GlobalCatalog::Result::Ok);
        size_t vertices=0;std::optional<RecordLease> lease;return encode(in,std::span(groups).first(n),packetLimit,vertices,lease);
    }
    std::array<jlong,3> beginViewport(Input& in,spatial::Window window,size_t groupCredit,size_t packetCredit,bool production=false){
        require(!cursor&&!stagedWire&&!edit&&cursorSerial<INT64_MAX&&groupCredit&&groupCredit<=(production?compactPackets:completeGroups)&&
            packetCredit&&packetCredit<=(production?compactPackets:completePackets));
        auto stop=[&]{return in.stop();};
        // Do not reserve a dense maximum for a sparse viewport. One bounded
        // small probe; retry only overflow with the caller's actual credit.
        const size_t first=std::min(groupCredit,size_t(1024));
        auto rows=catalog->queryRows(first);size_t n=0;
        auto result=catalog->query(identity,window,rows,n,stop);stopped(stop());
        if(result==GlobalCatalog::Result::Overflow&&first<groupCredit){
            rows=catalog->queryRows(0);rows=catalog->queryRows(groupCredit);
            result=catalog->query(identity,window,rows,n,stop);stopped(stop());
        }
        if(result==GlobalCatalog::Result::Overflow)throw Failure::Capacity;
        require(result==GlobalCatalog::Result::Ok);
        rows.resize(n);size_t packets=0;for(const auto& g:rows){if(g.count>packetCredit-packets)throw Failure::Capacity;packets+=g.count;}
        auto serial=++cursorSerial;cursor.emplace(Cursor{std::move(rows),0,0,serial,{},{}});return {serial,jlong(n),jlong(packets)};
    }
    int64_t beginOrderedViewport(spatial::Window window){
        require(!cursor&&!stagedWire&&!edit&&cursorSerial<INT64_MAX);
        auto ordered=catalog->beginOrdered(identity,window);require(bool(ordered));
        auto rows=catalog->queryRows(orderedRows);rows.clear();
        auto serial=++cursorSerial;cursor.emplace(Cursor{std::move(rows),0,0,serial,{},std::move(ordered)});return serial;
    }
    std::optional<std::vector<uint8_t>> nextVectorPlan(Input& in,int64_t id){
        namespace vs=vectorScene;require(cursor&&cursor->serial==id&&cursor->ordered);auto& c=*cursor;stopped(in.stop());
        if(c.pos==c.rows.size()&&!c.ordered->done()){
            c.rows.resize(orderedRows);size_t n=0;auto stop=[&]{return in.stop();};
            require(catalog->nextOrdered(*c.ordered,c.rows,n,stop)==GlobalCatalog::Result::Ok);stopped(stop());c.rows.resize(n);c.pos=0;
        }
        if(c.pos==c.rows.size()){c.lease.reset();return {};}
        size_t end=c.pos,bytes=vs::header;
        while(end<c.rows.size()){
            const size_t extra=vs::group+size_t(c.rows[end].count)*packetBytes;
            if(extra>vs::transferBytes-bytes)break;
            bytes+=extra;++end;
        }
        require(end>c.pos);auto result=vectorPlanRows(in,std::span(c.rows).subspan(c.pos,end-c.pos));c.pos=end;return result;
    }
    std::optional<std::vector<uint8_t>> nextViewport(Input& in,int64_t id,bool* singleChord=nullptr){
        require(cursor&&cursor->serial==id);auto& c=*cursor;stopped(in.stop());
        if(c.pos==c.rows.size()&&c.ordered&&!c.ordered->done()){
            c.rows.resize(orderedRows);size_t n=0;auto stop=[&]{return in.stop();};
            const auto r=catalog->nextOrdered(*c.ordered,c.rows,n,stop);stopped(stop());
            if(r==GlobalCatalog::Result::Overflow)throw Failure::Capacity;
            require(r==GlobalCatalog::Result::Ok);c.rows.resize(n);c.pos=0;
        }
        if(c.pos==c.rows.size()){c.lease.reset();return {};}
        const size_t packetLimit=c.ordered?orderedPackets:maxPackets;
        size_t end=c.pos,packets=0;while(end<c.rows.size()&&end-c.pos<maxGroups&&c.rows[end].count<=packetLimit-packets){packets+=c.rows[end].count;++end;}
        require(end>c.pos);size_t vertices=c.ordered?0:c.vertices;
        auto out=encode(in,std::span(c.rows).subspan(c.pos,end-c.pos),packetLimit,vertices,c.lease,singleChord);
        // Complete-batch path retains its original aggregate byte bound;
        // ordered review consumes and releases each verified bounded range.
        c.vertices=c.ordered?0:vertices;c.pos=end;
        if(end<c.rows.size()&&c.rows[end].id!=c.rows[end-1].id)c.lease.reset();
        else if(end==c.rows.size()&&(!c.ordered||c.ordered->done()))c.lease.reset();
        return out;
    }

    void prepareWire(Input& in,const ViewportTicket& ticket,spatial::Window window,size_t groupCredit,size_t packetCredit,bool production=false){
        auto plan=beginViewport(in,window,groupCredit,packetCredit,production);
        struct Reset {Session& s;~Reset(){s.cursor.reset();}} reset{*this};
        const size_t groups=size_t(plan[1]),packets=size_t(plan[2]);
        if(groups>groupCredit||packets>packetCredit)throw Failure::Capacity;
        bool singleChord=production&&groups==packets&&std::all_of(cursor->rows.begin(),cursor->rows.end(),
            [](const Group& g){return g.first==0&&g.count==1;});
        const bool beyondExpanded=groups>completeGroups||packets>completePackets;
        if(beyondExpanded&&!singleChord)throw Failure::Capacity;
        const size_t size=batchHeader+groups*groupBytes+packets*packetBytes;
        require(size<=(production?compactWireBytes:completeWireBytes));
        auto data=std::make_unique<uint8_t[]>(size);wirePeak=std::max(wirePeak,size);
        Writer w{data.get()};w.put(batchMagic);w.put(uint32_t(2));w.put(uint32_t(groups));w.put(uint32_t(packets));w.put(root.revision);
        size_t at=batchHeader,seenGroups=0,seenPackets=0;
        while(auto page=nextViewport(in,plan[0],production?&singleChord:nullptr)){
            if(beyondExpanded&&!singleChord)throw Failure::Capacity;
            require(page->size()>=batchHeader);Reader r{page->data()};require(r.get<uint32_t>()==batchMagic&&r.get<uint32_t>()==1);
            size_t g=r.get<uint32_t>(),p=r.get<uint32_t>();
            require(g&&g<=maxGroups&&p>=g&&p<=maxPackets&&g<=groups-seenGroups&&p<=packets-seenPackets&&r.get<int64_t>()==root.revision&&page->size()==batchHeader+g*groupBytes+p*packetBytes&&page->size()-batchHeader<=size-at);
            std::copy(page->begin()+batchHeader,page->end(),data.get()+at);
            at+=page->size()-batchHeader;seenGroups+=g;seenPackets+=p;
        }
        stopped(in.stop());require(at==size&&seenGroups==groups&&seenPackets==packets);
        if(singleChord){Writer version{data.get()+sizeof(uint32_t)};version.put(uint32_t(3));}
        stagedWire.emplace(StagedWire{ticket,window,std::move(data),size});++wireBuilds;
    }

    std::vector<document::Id> selectErase(Input& in,std::span<const double> path,double tolerance,size_t selectionCredit){
        dropOrdered(true);require(!cursor&&!stagedWire&&!edit);EraserSweep sweep(path,tolerance);auto stop=[&]{return in.stop();};
        // Bounded reverse-paint-order traversal. A broad candidate window
        // does not imply a broad edit. Keep only the exposed selected IDs;
        // the edit owner still enforces its atomic undo and queue budgets.
        auto ordered=catalog->beginOrdered(identity,sweep.window,true);require(bool(ordered));
        auto rows=catalog->queryRows(orderedRows);
        std::vector<document::Id> selected;selected.reserve(selectionCredit);
        std::optional<RecordLease> lease;document::Id active=0;bool exposed=false;
        auto finish=[&]{if(exposed){if(selected.size()==selectionCredit)throw Failure::Capacity;selected.push_back(active);}exposed=false;};
        while(!ordered->done()){
            size_t n=0;auto result=catalog->nextOrdered(*ordered,rows,n,stop);stopped(stop());
            if(result==GlobalCatalog::Result::Overflow)throw Failure::Capacity;
            require(result==GlobalCatalog::Result::Ok&&(n||ordered->done()));
            for(size_t i=0;i<n;++i){stopped(stop());const auto& g=rows[i];
                if(g.id!=active){finish();active=g.id;}
                leaseFor(in,g,lease,stop);require(g.geometry==lease->record.source.key.geometry);
                PacketRange range{};readLease(*lease,g.first,g.count,stop,range);require(range.count==g.count);
                for(uint32_t j=0;j<range.count;++j){stopped(stop());const auto& p=range.packets[j];VertexPacket v{};
                    require(p.span.ordinal==g.first+j&&spans::encloses(g.box,outward(p.box))&&materialize(p,lease->dx,lease->dy,v));
                    for(size_t k=0;k<v.count;k+=6)exposed|=sweep.chord(v.vertices[k],stop);
                    // Nothing below the already exposed ink can add coverage.
                    // This is the same full-interval test used by chord().
                    if(sweep.complete()){finish();stopped(stop());return selected;}
                }
            }
        }
        finish();
        stopped(stop());return selected;
    }

};
std::mutex mutex;std::unique_ptr<Session> session;jlong serial=0;
struct Lock {std::unique_lock<std::mutex> lock{mutex,std::try_to_lock};Lock(){require(lock.owns_lock());}};
Session& current(jlong token){require(session&&token==serial&&session->owner==std::this_thread::get_id());return *session;}
void error(JNIEnv* e,const char* message,const char* type="java/lang/IllegalStateException"){if(!e->ExceptionCheck()){Local c(e,e->FindClass(type));if(c.ref)e->ThrowNew(static_cast<jclass>(c.ref),message);}}
template<class F> auto guard(JNIEnv* e,F&& fn)->decltype(fn()) {try{return fn();}catch(spatial::Failure f){switch(f){case spatial::Failure::Cancelled:error(e,"Obsolete span request");break;case spatial::Failure::Capacity:case spatial::Failure::OverlayFull:error(e,"Span capacity exceeded","com/infinipaint/storage/SpanPort$CapacityException");break;case spatial::Failure::Io:error(e,"Span backing I/O failed");break;default:error(e,"Invalid or unavailable span request");break;}}catch(...){error(e,"Span worker failed");}return {};}
}
#define SPAN(name) Java_com_infinipaint_storage_SpanPort_##name
extern "C" {
JNIEXPORT jlong JNICALL SPAN(prepare)(JNIEnv* e,jclass,jstring path,jlong hi,jlong lo,jlong rev,jlong ceiling,jlong head,jlong tail,jlong count,jobject source){return guard(e,[&]()->jlong{Lock lock;require(!session&&path&&serial<INT64_MAX&&count>=0&&uint64_t(count)<=SIZE_MAX);const char* chars=e->GetStringUTFChars(path,nullptr);require(chars);struct Release{JNIEnv* e;jstring path;const char* chars;~Release(){e->ReleaseStringUTFChars(path,chars);}}release{e,path,chars};
    Input in(e,source);Root root{uuid(hi,lo),rev,ceiling,head,tail,count};auto candidate=std::make_unique<Session>(chars,root);candidate->prepare(in);session=std::move(candidate);return ++serial;});}
JNIEXPORT jlong JNICALL SPAN(prepareReopen)(JNIEnv* e,jclass,jstring path,jlong hi,jlong lo,jlong rev,jlong ceiling,jlong head,jlong tail,jlong count,jobject source){return guard(e,[&]()->jlong{Lock lock;require(!session&&path&&serial<INT64_MAX&&count>=0&&uint64_t(count)<=SIZE_MAX);const char* chars=e->GetStringUTFChars(path,nullptr);require(chars);struct Release{JNIEnv* e;jstring path;const char* chars;~Release(){e->ReleaseStringUTFChars(path,chars);}}release{e,path,chars};
    Input in(e,source);Root root{uuid(hi,lo),rev,ceiling,head,tail,count};auto candidate=std::make_unique<Session>(chars,root);candidate->prepare(in,true);session=std::move(candidate);return ++serial;});}
JNIEXPORT jbyteArray JNICALL SPAN(query)(JNIEnv* e,jclass,jlong token,jlong hi,jlong lo,jlong rev,jdouble minX,jdouble minY,jdouble maxX,jdouble maxY,jint groups,jint packets,jobject source){return guard(e,[&]()->jbyteArray{Lock lock;auto& s=current(token);require(s.root.doc==uuid(hi,lo)&&s.root.revision==rev&&groups>0&&size_t(groups)<=maxGroups&&packets>0&&size_t(packets)<=maxPackets);Input in(e,source);auto bytes=s.query(in,{minX,minY,maxX,maxY},size_t(groups),size_t(packets));auto a=e->NewByteArray(jsize(bytes.size()));if(a)e->SetByteArrayRegion(a,0,jsize(bytes.size()),reinterpret_cast<const jbyte*>(bytes.data()));in.check();return a;});}
JNIEXPORT jbyteArray JNICALL SPAN(vectorPlan)(JNIEnv* e,jclass,jlong token,jlong hi,jlong lo,jlong rev,jdouble minX,jdouble minY,jdouble maxX,jdouble maxY,jint credit,jobject source){return guard(e,[&]()->jbyteArray{Lock lock;auto& s=current(token);require(s.root.doc==uuid(hi,lo)&&s.root.revision==rev&&credit>0);Input in(e,source);auto bytes=s.vectorPlan(in,{minX,minY,maxX,maxY},size_t(credit));auto a=e->NewByteArray(jsize(bytes.size()));in.check();require(a);e->SetByteArrayRegion(a,0,jsize(bytes.size()),reinterpret_cast<const jbyte*>(bytes.data()));in.check();return a;});}
JNIEXPORT jbyteArray JNICALL SPAN(vectorRead)(JNIEnv* e,jclass,jlong token,jlong hi,jlong lo,jlong rev,jbyteArray plan,jobject source){return guard(e,[&]()->jbyteArray{Lock lock;auto& s=current(token);require(s.root.doc==uuid(hi,lo)&&s.root.revision==rev&&plan);Input in(e,source);const auto n=e->GetArrayLength(plan);require(n>=jsize(vectorScene::header)&&size_t(n)<=vectorScene::transferBytes);std::vector<uint8_t> input(size_t(n),0);e->GetByteArrayRegion(plan,0,n,reinterpret_cast<jbyte*>(input.data()));in.check();auto bytes=s.vectorRead(in,input);auto a=e->NewByteArray(jsize(bytes.size()));in.check();require(a);e->SetByteArrayRegion(a,0,jsize(bytes.size()),reinterpret_cast<const jbyte*>(bytes.data()));in.check();return a;});}
JNIEXPORT jbyteArray JNICALL SPAN(nextVectorPlan)(JNIEnv* e,jclass,jlong token,jlong cursor,jobject source){return guard(e,[&]()->jbyteArray{Lock lock;auto& s=current(token);try{Input in(e,source);auto bytes=s.nextVectorPlan(in,cursor);if(!bytes)return nullptr;auto a=e->NewByteArray(jsize(bytes->size()));in.check();require(a);e->SetByteArrayRegion(a,0,jsize(bytes->size()),reinterpret_cast<const jbyte*>(bytes->data()));in.check();return a;}catch(...){s.cursor.reset();throw;}});}
JNIEXPORT jbyteArray JNICALL SPAN(readVectorPage)(JNIEnv* e,jclass,jlong token,jlong cursor,jbyteArray plan,jobject source){return guard(e,[&]()->jbyteArray{Lock lock;auto& s=current(token);require(s.cursor&&s.cursor->serial==cursor&&s.cursor->ordered&&plan);try{Input in(e,source);const auto n=e->GetArrayLength(plan);require(n>=jsize(vectorScene::header)&&size_t(n)<=vectorScene::transferBytes);std::vector<uint8_t> input(size_t(n),0);e->GetByteArrayRegion(plan,0,n,reinterpret_cast<jbyte*>(input.data()));in.check();auto bytes=s.vectorReadRows(in,input,s.cursor->lease);auto a=e->NewByteArray(jsize(bytes.size()));in.check();require(a);e->SetByteArrayRegion(a,0,jsize(bytes.size()),reinterpret_cast<const jbyte*>(bytes.data()));in.check();return a;}catch(...){s.cursor.reset();throw;}});}
JNIEXPORT jlongArray JNICALL SPAN(beginViewport)(JNIEnv* e,jclass,jlong token,jlong hi,jlong lo,jlong rev,jdouble minX,jdouble minY,jdouble maxX,jdouble maxY,jint groups,jint packets,jobject source){return guard(e,[&]()->jlongArray{Lock lock;auto& s=current(token);require(s.root.doc==uuid(hi,lo)&&s.root.revision==rev);Input in(e,source);require(groups>0&&packets>0);auto data=s.beginViewport(in,{minX,minY,maxX,maxY},size_t(groups),size_t(packets));try{auto a=e->NewLongArray(data.size());in.check();require(a);e->SetLongArrayRegion(a,0,data.size(),data.data());in.check();return a;}catch(...){s.cursor.reset();throw;}});}
JNIEXPORT jlong JNICALL SPAN(beginOrderedViewport)(JNIEnv* e,jclass,jlong token,jlong hi,jlong lo,jlong rev,jdouble minX,jdouble minY,jdouble maxX,jdouble maxY){return guard(e,[&]()->jlong{Lock lock;auto& s=current(token);require(s.root.doc==uuid(hi,lo)&&s.root.revision==rev);return s.beginOrderedViewport({minX,minY,maxX,maxY});});}
JNIEXPORT jbyteArray JNICALL SPAN(nextViewport)(JNIEnv* e,jclass,jlong token,jlong cursor,jobject source){return guard(e,[&]()->jbyteArray{Lock lock;auto& s=current(token);require(s.cursor&&s.cursor->serial==cursor);try{Input in(e,source);auto bytes=s.nextViewport(in,cursor);if(!bytes)return nullptr;auto a=e->NewByteArray(jsize(bytes->size()));in.check();require(a);e->SetByteArrayRegion(a,0,jsize(bytes->size()),reinterpret_cast<const jbyte*>(bytes->data()));in.check();return a;}catch(...){s.cursor.reset();throw;}});}
JNIEXPORT void JNICALL SPAN(endViewport)(JNIEnv* e,jclass,jlong token,jlong cursor){guard(e,[&]{Lock lock;auto& s=current(token);if(s.cursor&&s.cursor->serial==cursor)s.cursor.reset();return true;});}
JNIEXPORT void JNICALL SPAN(startEdit)(JNIEnv* e,jclass,jlong token){guard(e,[&]{Lock lock;current(token).startEdit();return true;});}
JNIEXPORT void JNICALL SPAN(captureEdit)(JNIEnv* e,jclass,jlong token,jlong id,jboolean geometry,jobject source){guard(e,[&]{Lock lock;auto& s=current(token);try{Input in(e,source);s.captureEdit(in,id,geometry==JNI_TRUE);}catch(...){s.edit.reset();throw;}return true;});}
JNIEXPORT void JNICALL SPAN(publishEdit)(JNIEnv* e,jclass,jlong token,jlong hi,jlong lo,jlong rev,jlong ceiling,jlong head,jlong tail,jlong count,jobject source){guard(e,[&]{Lock lock;auto& s=current(token);try{Input in(e,source);s.publishEdit(in,{uuid(hi,lo),rev,ceiling,head,tail,count});}catch(...){s.edit.reset();s.catalog->reset();throw;}return true;});}
JNIEXPORT void JNICALL SPAN(abortEdit)(JNIEnv* e,jclass,jlong token){guard(e,[&]{Lock lock;current(token).edit.reset();return true;});}
JNIEXPORT void JNICALL SPAN(invalidate)(JNIEnv* e,jclass,jlong token){guard(e,[&]{Lock lock;auto& s=current(token);s.dropOrdered(true);require(!s.cursor&&!s.stagedWire);s.edit.reset();s.catalog->reset();return true;});}
JNIEXPORT jlongArray JNICALL SPAN(counters)(JNIEnv* e,jclass,jlong token){return guard(e,[&]()->jlongArray{Lock lock;auto& s=current(token);std::array<jlong,17> data{jlong(s.indexStats.builds.load()),jlong(s.spanStats.builds.load()),jlong(s.spanStats.hits.load()),jlong(s.spanStats.directReads.load()),jlong(s.spanStats.rawSamples.load()),jlong(s.spanStats.hashSamples.load()),jlong(s.backing->peakReserved),jlong(s.indexStats.dynamicPeak.load()),jlong(s.inlineReplays),jlong(s.spanStats.bytes.load()),jlong(s.spanStats.peakBytes.load()),jlong(s.backing->peakAllocated),jlong(s.backing->quotaRefusals),jlong(s.backing->discards),jlong(s.stagedWire?s.stagedWire->size:0),jlong(s.wirePeak),jlong(s.wireBuilds)};auto a=e->NewLongArray(data.size());if(a)e->SetLongArrayRegion(a,0,data.size(),data.data());return a;});}
JNIEXPORT void JNICALL SPAN(close)(JNIEnv* e,jclass,jlong token){guard(e,[&]{Lock lock;auto& s=current(token);s.dropOrdered(true);require(!s.cursor&&!s.stagedWire&&!s.edit);session.reset();return true;});}
// The viewport exchange is independent of the canonical session mutex. UI
// intent changes never wait for a SQLite read or decoder held by the worker.
JNIEXPORT jlong JNICALL SPAN(exchangeRequest)(JNIEnv*,jclass,jlong hi,jlong lo,jlong revision,jlong scene,jlong camera,jlong context,jdouble x,jdouble y,jdouble zoom,jint width,jint height){
    if(scene<=0||camera<=0||context<=0)return 0;
    return jlong(streamedViewportExchange().request({uint64_t(hi),uint64_t(lo),uint64_t(scene),uint64_t(camera),uint64_t(context),revision,x,y,zoom,width,height}).serial);
}
JNIEXPORT jboolean JNICALL SPAN(exchangeReuse)(JNIEnv*,jclass,jlong hi,jlong lo,jlong revision,jlong scene,jlong camera,jlong context,
        jdouble x,jdouble y,jdouble zoom,jint width,jint height){
    ViewportStamp stamp{uint64_t(hi),uint64_t(lo),uint64_t(scene),uint64_t(camera),uint64_t(context),revision,x,y,zoom,width,height};
    return streamedViewportExchange().reuse(stamp)?JNI_TRUE:JNI_FALSE;
}
JNIEXPORT jint JNICALL SPAN(exchangeAdoptCovered)(JNIEnv*,jclass,jlong hi,jlong lo,jlong revision,jlong scene,jlong camera,jlong context,
        jdouble x,jdouble y,jdouble zoom,jint width,jint height){
    ViewportStamp stamp{uint64_t(hi),uint64_t(lo),uint64_t(scene),uint64_t(camera),uint64_t(context),revision,x,y,zoom,width,height};
    return jint(streamedViewportExchange().adoptCovered(stamp));
}
JNIEXPORT void JNICALL SPAN(exchangeCancel)(JNIEnv*,jclass){streamedViewportExchange().cancel();}
JNIEXPORT void JNICALL SPAN(exchangeCollect)(JNIEnv*,jclass){streamedViewportExchange().collect();Lock lock;if(session&&session->owner==std::this_thread::get_id())session->collectOrdered();}
JNIEXPORT jint JNICALL SPAN(exchangeAvailable)(JNIEnv*,jclass,jlong serialId){
    auto& ex=streamedViewportExchange();auto ticket=ex.desired();
    if(!serialId||ticket.serial!=uint64_t(serialId))return jint(ViewportExchange::Stage::Obsolete);
    return jint(ex.available(ticket));
}
// Production-only native wire lease. All canonical callbacks happen in
// prepareStage's pinned source transaction. finishStage is a separate call
// after the Java read transaction commits; discard is safe on every exit.
JNIEXPORT jint JNICALL SPAN(prepareStage)(JNIEnv* e,jclass,jlong token,jlong serialId,jlong hi,jlong lo,jlong revision,jlong scene,jlong camera,jlong context,
        jdouble x0,jdouble y0,jdouble x1,jdouble y1,jint groups,jint packets,jobject source){return guard(e,[&]()->jint{
    Lock lock;auto& s=current(token);s.collectOrdered();require(!s.stagedWire&&!s.cursor&&!s.edit&&s.root.doc==uuid(hi,lo)&&s.root.revision==revision);
    auto& ex=streamedViewportExchange();auto ticket=ex.desired();
    if(!serialId||ticket.serial!=uint64_t(serialId))return jint(ViewportExchange::Stage::Obsolete);
    const auto& v=ticket.stamp;const spatial::Window window{x0,y0,x1,y1};
    require(v.docHi==uint64_t(hi)&&v.docLo==uint64_t(lo)&&v.revision==revision&&v.scene==uint64_t(scene)&&v.camera==uint64_t(camera)&&v.context==uint64_t(context)&&authorizedWindow(window,v.window()));
    auto result=ex.available(ticket);if(result!=ViewportExchange::Stage::Ready)return jint(result);
    Input in(e,source);require(groups>0&&packets>0);s.prepareWire(in,ticket,window,size_t(groups),size_t(packets));
    if(!ex.current(ticket)){s.stagedWire.reset();return jint(ViewportExchange::Stage::Obsolete);}
    return jint(ViewportExchange::Stage::Ready);
});}
JNIEXPORT jint JNICALL SPAN(prepareDemandStage)(JNIEnv* e,jclass,jlong token,jlong serialId,jlong hi,jlong lo,jlong revision,jlong scene,jlong camera,jlong context,
        jboolean prefetch,jobject source){return guard(e,[&]()->jint{
    Lock lock;auto& s=current(token);s.collectOrdered();require(!s.stagedWire&&!s.cursor&&!s.edit&&s.root.doc==uuid(hi,lo)&&s.root.revision==revision);
    auto& ex=streamedViewportExchange();const auto ticket=ex.desired();
    if(!serialId||ticket.serial!=uint64_t(serialId))return jint(ViewportExchange::Stage::Obsolete);
    const auto& v=ticket.stamp;require(v.docHi==uint64_t(hi)&&v.docLo==uint64_t(lo)&&v.revision==revision&&
        v.scene==uint64_t(scene)&&v.camera==uint64_t(camera)&&v.context==uint64_t(context));
    const auto result=ex.available(ticket);if(result!=ViewportExchange::Stage::Ready)return jint(result);
    Input in(e,source);
    if(prefetch==JNI_TRUE){
        const auto margin=prefetchWindow(v.window());
        if(margin.valid()&&!sameWindow(margin,v.window())){
            try{s.prepareWire(in,ticket,margin,compactPackets,compactPackets,true);}
            catch(Failure failure){if(failure!=Failure::Capacity)throw;stopped(in.stop());}
        }
    }
    if(!s.stagedWire)s.prepareWire(in,ticket,v.window(),compactPackets,compactPackets,true);
    if(!ex.current(ticket)){s.stagedWire.reset();return jint(ViewportExchange::Stage::Obsolete);}
    return jint(ViewportExchange::Stage::Ready);
});}
// A production ordered slice pins its own canonical read transaction. The
// worker does not retain Java refs or a verified record lease across commits.
// Exactly one sequence can be in flight; edits cancel it before mutation.
JNIEXPORT jint JNICALL SPAN(prepareOrderedStage)(JNIEnv* e,jclass,jlong token,jlong serialId,jlong hi,jlong lo,jlong revision,jlong scene,jlong camera,jlong context,jobject source){return guard(e,[&]()->jint{
    Lock lock;auto& s=current(token);s.collectOrdered();require(!s.stagedWire&&!s.edit&&s.root.doc==uuid(hi,lo)&&s.root.revision==revision);
    auto& ex=streamedViewportExchange();const auto ticket=ex.desired();
    if(!serialId||ticket.serial!=uint64_t(serialId))return jint(ViewportExchange::Stage::Obsolete);
    const auto& v=ticket.stamp;require(v.docHi==uint64_t(hi)&&v.docLo==uint64_t(lo)&&v.revision==revision&&v.scene==uint64_t(scene)&&v.camera==uint64_t(camera)&&v.context==uint64_t(context));
    auto result=ex.available(ticket);if(result!=ViewportExchange::Stage::Ready)return jint(result);
    try{
        if(!s.orderedTicket){s.beginOrderedViewport(v.window());s.orderedTicket=ticket;}
        require(s.cursor&&s.orderedTicket==ticket);Input in(e,source);auto bytes=s.nextViewport(in,s.cursor->serial);
        s.cursor->lease.reset();stopped(in.stop());
        if(!ex.current(ticket)){s.dropOrdered();return jint(ViewportExchange::Stage::Obsolete);}
        size_t n=bytes?bytes->size():0;auto data=n?std::make_unique<uint8_t[]>(n):nullptr;
        if(n)std::copy(bytes->begin(),bytes->end(),data.get());
        s.stagedWire.emplace(Session::StagedWire{ticket,v.window(),std::move(data),n,true,!bytes,s.orderedRange});
        return jint(ViewportExchange::Stage::Ready);
    }catch(...){s.dropOrdered(true);throw;}
});}
JNIEXPORT jint JNICALL SPAN(finishStage)(JNIEnv* e,jclass,jlong token,jlong serialId){return guard(e,[&]()->jint{
    Lock lock;auto& s=current(token);
    if(!s.stagedWire||s.stagedWire->ticket.serial!=uint64_t(serialId))return jint(ViewportExchange::Stage::Obsolete);
    auto wire=std::move(*s.stagedWire);s.stagedWire.reset();
    auto stop=[](){return false;};auto& ex=streamedViewportExchange();
    if(wire.ordered){
        require(s.orderedTicket==wire.ticket&&wire.range==s.orderedRange);
        auto r=ex.stageOrdered(wire.ticket,wire.window,std::span(wire.bytes.get(),wire.size),wire.range,wire.terminal,s.orderedBoundary,stop);
        if(r!=ViewportExchange::Stage::Ready){s.dropOrdered(true);return jint(r);}
        if(wire.terminal){s.dropOrdered();return jint(r);}
        ++s.orderedRange;return 4; // MORE: wait for GL credit before next page.
    }
    return jint(ex.stage(wire.ticket,wire.window,std::span(wire.bytes.get(),wire.size),stop));
});}
JNIEXPORT void JNICALL SPAN(discardStage)(JNIEnv* e,jclass,jlong token,jlong serialId){guard(e,[&]{Lock lock;auto& s=current(token);if(s.stagedWire&&s.stagedWire->ticket.serial==uint64_t(serialId)){if(s.stagedWire->ordered)s.dropOrdered(true);else s.stagedWire.reset();}return true;});}
JNIEXPORT jint JNICALL SPAN(exchangeStage)(JNIEnv* e,jclass,jlong serialId,jlong hi,jlong lo,jlong revision,jlong scene,jlong camera,jlong context,
        jdouble x0,jdouble y0,jdouble x1,jdouble y1,jbyteArray wire){
    auto& ex=streamedViewportExchange();const auto ticket=ex.desired();
    if(!serialId||ticket.serial!=uint64_t(serialId))return jint(ViewportExchange::Stage::Obsolete);
    const auto& v=ticket.stamp;const spatial::Window queried{x0,y0,x1,y1};
    if(v.docHi!=uint64_t(hi)||v.docLo!=uint64_t(lo)||v.revision!=revision||v.scene!=uint64_t(scene)||
       v.camera!=uint64_t(camera)||v.context!=uint64_t(context)||!authorizedWindow(queried,v.window()))
        return jint(ViewportExchange::Stage::Invalid);
    auto result=ex.available(ticket);if(result!=ViewportExchange::Stage::Ready)return jint(result);
    try {
        if(!wire)return jint(ViewportExchange::Stage::Invalid);
        const auto n=e->GetArrayLength(wire);if(n<jsize(batchHeader)||size_t(n)>completeWireBytes)return jint(ViewportExchange::Stage::Invalid);
        std::vector<uint8_t> copy(n);e->GetByteArrayRegion(wire,0,n,reinterpret_cast<jbyte*>(copy.data()));
        if(e->ExceptionCheck())return jint(ViewportExchange::Stage::Invalid);
        auto stop=[](){return false;};return jint(ex.stage(ticket,queried,copy,stop));
    }catch(...){return jint(ViewportExchange::Stage::Invalid);}
}

}

// The paged edit owner is deliberately independent of the derived generation:
// a stale/rebuilt sidecar cannot destroy pending canonical edits or history.
namespace {
using Paged=engine::document::PagedDocument;
using EditStatus=engine::document::Status;
auto& livePort=engine::tablet::pagedLivePort();
engine::tablet::PagedLivePort::Slot& pagedSlot(jlong t){auto* slot=livePort.find(uint64_t(t));require(slot&&slot->worker==std::this_thread::get_id());return *slot;}
Paged& pagedCurrent(jlong t){return *pagedSlot(t).owner;}
struct PagedReader final:document::PagedSource {
    Input& in;Root root;
    PagedReader(Input& input,const document::PagedRoot& r):in(input),root{r.doc,r.revision,r.ceiling,r.head,r.tail,int64_t(r.count)}{}
    EditStatus read(document::Id id,bool payload,size_t maxBytes,document::Record& out)override {
        stopped(in.stop());auto bytes=in.metadata(id);if(!bytes)return EditStatus::Invalid;
        auto row=decode(root,*bytes);if(row.source.key.id!=id)return EditStatus::Invalid;
        out={{},row.prev,row.next,row.content,row.source.key.geometry};if(!payload)return EditStatus::Ok;
        constexpr size_t overhead=sizeof(document::Ink)+sizeof(document::Record)+16*sizeof(void*);
        if(maxBytes<overhead||row.source.samples>(maxBytes-overhead)/sizeof(input::RawInputPoint))return EditStatus::HistoryLimit;
        document::Brush brush{};double dx=0,dy=0;require(document::wire::readHeader(row.source.header,brush,dx,dy));
        input::RawInputStroke raw(row.source.samples);if(raw.capacity()>(maxBytes-overhead)/sizeof(input::RawInputPoint))return EditStatus::HistoryLimit;
        Chunks chunks{in,size_t(row.source.samples)*document::wire::sampleBytes};document::SourceDigest hash;hash.update(row.source.header);
        std::array<uint8_t,64*document::wire::sampleBytes> buffer{};
        for(size_t at=0;at<raw.size();){auto n=chunks(buffer);require(n&&n%document::wire::sampleBytes==0);auto count=n/document::wire::sampleBytes;require(count<=raw.size()-at);
            auto b=std::span(buffer).first(n);require(document::wire::readSamples(b,at?raw[at-1].timestamp:-1,std::span(raw).subspan(at,count)));hash.update(b);at+=count;}
        require(!chunks(buffer)&&hash.finish()==row.source.key.digest);out.value={std::make_shared<const document::Ink>(std::move(raw),brush),dx,dy};return out.value.ink->valid()?EditStatus::Ok:EditStatus::Invalid;
    }
};
template<class T> jbyteArray pagedBytes(JNIEnv* env,const T& bytes){auto a=env->NewByteArray(jsize(bytes.size()));if(a)env->SetByteArrayRegion(a,0,jsize(bytes.size()),reinterpret_cast<const jbyte*>(bytes.data()));return a;}
template<size_t N> jlongArray pagedLongs(JNIEnv* env,const std::array<jlong,N>& values){auto a=env->NewLongArray(N);if(a)env->SetLongArrayRegion(a,0,N,values.data());return a;}
}
#define PAGED(name) Java_com_infinipaint_storage_PagedPort_##name
extern "C" {
JNIEXPORT jlong JNICALL PAGED(open)(JNIEnv* e,jclass,jlong token,jlong first,jlong last){return guard(e,[&]()->jlong{Lock lock;std::lock_guard editLock(livePort.mutex);auto& s=current(token);require(s.catalog->ready()&&s.root.count>=0&&uint64_t(s.root.count)<=SIZE_MAX);
    auto candidate=std::make_unique<Paged>(document::PagedRoot{s.root.doc,s.root.revision,s.root.head,s.root.tail,s.root.ceiling,size_t(s.root.count)});
    require(candidate->grant(first,last));auto id=livePort.install(std::move(candidate));require(id);return jlong(id);});}
JNIEXPORT jlongArray JNICALL PAGED(state)(JNIEnv* e,jclass,jlong token){return guard(e,[&]{Lock lock;std::lock_guard editLock(livePort.mutex);auto& p=pagedCurrent(token);const auto& r=p.root();return pagedLongs(e,std::array<jlong,10>{r.revision,p.durable(),r.head,r.tail,jlong(r.count),r.ceiling,p.nextId(),jlong(p.pendingCount()),jlong(p.historyBytes()),jlong(p.pendingBytes())});});}
JNIEXPORT jint JNICALL PAGED(append)(JNIEnv* e,jclass,jlong token,jbyteArray header,jint samples,jobject source){return guard(e,[&]()->jint{Lock lock;std::lock_guard editLock(livePort.mutex);auto& p=pagedCurrent(token);
    if(uint64_t(token)==livePort.active)return jint(EditStatus::Conflict);
    if(!header||!source||e->GetArrayLength(header)!=document::wire::headerBytes||samples<=0||samples>1000000)return jint(EditStatus::Invalid);
    document::wire::Header h{};e->GetByteArrayRegion(header,0,h.size(),reinterpret_cast<jbyte*>(h.data()));require(!e->ExceptionCheck());document::Brush brush{};double dx=0,dy=0;
    if(!document::wire::readHeader(h,brush,dx,dy))return jint(EditStatus::Invalid);
    auto status=p.reserveStroke();if(status!=EditStatus::Ok)return jint(status);
    struct Cancel {Paged& p;bool done=false;~Cancel(){if(!done)p.cancelStroke();}} cancel{p};
    if(!p.acceptsStrokeCapacity(size_t(samples)))return jint(EditStatus::HistoryLimit);
    input::RawInputStroke raw(samples);if(!p.acceptsStrokeCapacity(raw.capacity()))return jint(EditStatus::HistoryLimit);
    Local cls(e,e->GetObjectClass(source));require(cls.ref&&!e->ExceptionCheck());auto method=e->GetMethodID(static_cast<jclass>(cls.ref),"read","(I)[B");require(method&&!e->ExceptionCheck());
    std::array<uint8_t,document::wire::chunkSamples*document::wire::sampleBytes> buffer{};
    for(size_t at=0,ordinal=0;at<raw.size();++ordinal){const size_t count=std::min(document::wire::chunkSamples,raw.size()-at);const size_t bytes=count*document::wire::sampleBytes;
        Local chunk(e,e->CallObjectMethod(source,method,jint(ordinal)));require(chunk.ref&&!e->ExceptionCheck());auto a=static_cast<jbyteArray>(chunk.ref);require(e->GetArrayLength(a)==jsize(bytes));
        e->GetByteArrayRegion(a,0,jsize(bytes),reinterpret_cast<jbyte*>(buffer.data()));require(!e->ExceptionCheck());
        require(document::wire::readSamples(std::span(buffer).first(bytes),at?raw[at-1].timestamp:-1,std::span(raw).subspan(at,count)));at+=count;}
    status=p.commitStroke({std::make_shared<const document::Ink>(std::move(raw),brush),dx,dy});cancel.done=status==EditStatus::Ok;return jint(status);});}
JNIEXPORT jint JNICALL PAGED(command)(JNIEnv* e,jclass,jlong token,jlong revision,jint operation,jlongArray ids,jobject source){return guard(e,[&]()->jint{Lock lock;std::lock_guard editLock(livePort.mutex);auto& p=pagedCurrent(token);
    if(!livePort.workerEdit(uint64_t(token))||revision!=p.root().revision)return jint(EditStatus::Conflict);
    if(!source){if(operation==1)return jint(p.undo(revision));if(operation==2)return jint(p.redo(revision));return jint(EditStatus::Conflict);}
    Input input(e,source);PagedReader reader(input,p.root());
    if(operation==1)return jint(p.undo(revision,&reader));
    if(operation==2)return jint(p.redo(revision,&reader));
    if(operation==3)return jint(p.clear(revision,reader));
    if(operation!=4||!ids)return jint(EditStatus::Invalid);
    auto n=e->GetArrayLength(ids);if(n<0||size_t(n)>eraseGroupLimit)return jint(EditStatus::HistoryLimit);
    std::vector<jlong> selected(n);if(n)e->GetLongArrayRegion(ids,0,n,selected.data());require(!e->ExceptionCheck());
    std::vector<document::Edit> edits;edits.reserve(selected.size());for(auto id:selected)edits.push_back({document::Edit::Remove,id,{}});
    return jint(p.edit(revision,edits,reader));});}
JNIEXPORT jint JNICALL PAGED(erase)(JNIEnv* e,jclass,jlong token,jlong spanToken,jlong revision,jdoubleArray path,jdouble tolerance,jobject source){return guard(e,[&]()->jint{Lock lock;std::lock_guard editLock(livePort.mutex);auto& p=pagedCurrent(token);auto& s=current(spanToken);const auto& r=p.root();
    if(!livePort.workerEdit(uint64_t(token))||!source||!path||revision!=r.revision||p.durable()!=revision||s.root.doc!=r.doc||s.root.revision!=revision||s.root.head!=r.head||s.root.tail!=r.tail||uint64_t(s.root.count)!=r.count)return jint(EditStatus::Conflict);
    auto n=e->GetArrayLength(path);if(n<2||n>8192||n%2)return jint(EditStatus::Invalid);
    std::vector<double> points(n);e->GetDoubleArrayRegion(path,0,n,points.data());require(!e->ExceptionCheck());Input in(e,source);
    try{
        auto selected=s.selectErase(in,points,tolerance,p.removalSelectionCredit());std::vector<document::Edit> edits;edits.reserve(selected.size());
        for(auto id:selected)edits.push_back({document::Edit::Remove,id,{}});
        std::vector<document::Id>().swap(selected);
        PagedReader reader(in,r);stopped(in.stop());return jint(p.edit(revision,edits,reader));
    }catch(Failure f){if(f==Failure::Capacity)return jint(EditStatus::HistoryLimit);throw;}
});}
JNIEXPORT jlongArray JNICALL PAGED(delta)(JNIEnv* e,jclass,jlong token){return guard(e,[&]()->jlongArray{Lock lock;std::lock_guard editLock(livePort.mutex);auto& slot=pagedSlot(token);auto& p=*slot.owner;auto& pagedSave=slot.saving;auto next=p.nextSave();if(!next){require(!pagedSave);return nullptr;}require(!pagedSave||pagedSave==next);pagedSave=next;
    return pagedLongs(e,std::array<jlong,5>{next->base,next->head,next->tail,jlong(next->count),jlong(next->rows.size())});});}
JNIEXPORT jlongArray JNICALL PAGED(row)(JNIEnv* e,jclass,jlong token,jint index){return guard(e,[&]{Lock lock;std::lock_guard editLock(livePort.mutex);auto& pagedSave=pagedSlot(token).saving;require(bool(pagedSave));const auto& r=pagedSave->rows.at(index);
    return pagedLongs(e,std::array<jlong,6>{r.id,r.prev,r.next,r.payloadChanged,r.value.ink?jlong(r.value.ink->samples.size()):0,r.geometry});});}
JNIEXPORT jbyteArray JNICALL PAGED(header)(JNIEnv* e,jclass,jlong token,jint index){return guard(e,[&]{Lock lock;std::lock_guard editLock(livePort.mutex);auto& pagedSave=pagedSlot(token).saving;require(bool(pagedSave));document::wire::Header h{};require(document::changeHeader(pagedSave->rows.at(index),h));return pagedBytes(e,h);});}
JNIEXPORT jbyteArray JNICALL PAGED(data)(JNIEnv* e,jclass,jlong token,jint index,jint ordinal){return guard(e,[&]{Lock lock;std::lock_guard editLock(livePort.mutex);auto& pagedSave=pagedSlot(token).saving;require(bool(pagedSave));std::vector<uint8_t> b;require(document::changeChunk(pagedSave->rows.at(index),ordinal,b));return pagedBytes(e,b);});}
JNIEXPORT void JNICALL PAGED(ack)(JNIEnv* e,jclass,jlong token){guard(e,[&]{Lock lock;std::lock_guard editLock(livePort.mutex);auto& slot=pagedSlot(token);auto& p=*slot.owner;auto& pagedSave=slot.saving;require(pagedSave&&p.acknowledge(pagedSave));pagedSave.reset();return true;});}
JNIEXPORT jboolean JNICALL PAGED(refill)(JNIEnv* e,jclass,jlong token,jlong first,jlong last){return guard(e,[&]()->jboolean{Lock lock;std::lock_guard editLock(livePort.mutex);return pagedCurrent(token).grant(first,last)?JNI_TRUE:JNI_FALSE;});}
JNIEXPORT void JNICALL PAGED(close)(JNIEnv* e,jclass,jlong token){guard(e,[&]{Lock lock;std::lock_guard editLock(livePort.mutex);(void)pagedCurrent(token);require(livePort.close(uint64_t(token)));return true;});}
}
