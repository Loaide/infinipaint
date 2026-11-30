#include "tablet/span_cache.hpp"
#include "tablet/global_span_catalog.hpp"
#include "m04_sqlite_page_backing.hpp"
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <random>
#include <cstring>
using namespace engine;
namespace d=document;namespace sp=tablet::spans;
static void check(bool b,const char* msg){if(!b){std::fprintf(stderr,"FAIL %s\n",msg);std::abort();}}
static auto noStop=[](){return false;};
struct Temp {char path[64]="/tmp/ip-verified-XXXXXX";Temp(){check(mkdtemp(path)!=nullptr,"temp");}~Temp(){std::filesystem::remove_all(path);}};
// Independent copy of the legacy v1 quad formula, with translation after
// descriptor generation. It intentionally does not call chordVertices.
static sp::V1Chord oldQuad(float ax,float ay,float bx,float by,float a,float b,double tx,double ty){
    float dx=bx-ax,dy=by-ay,len=std::hypot(dx,dy);
    if(len<.0001f){dx=1;dy=0;len=0;}else{dx/=len;dy/=len;}
    auto make=[&](float u,float v){return sp::V1Vertex{ax,ay,u,v,len,a,b<0?a:b,dx,dy};};
    sp::V1Chord result{make(0,-1),make(1,-1),make(1,1),make(0,-1),make(1,1),make(0,1)};
    if(tx!=0||ty!=0)for(auto& v:result){v.x=float(double(v.x)+tx);v.y=float(double(v.y)+ty);}
    return result;
}
struct Fixture {
    sp::VerifiedSource source{};d::Brush brush{};double tx=8.5,ty=-3.5;
    std::vector<uint8_t> raw;std::vector<d::ReplaySpan> spans;std::vector<sp::V1Vertex> vertices;std::vector<uint32_t> starts;
    static bool emit(void* context,const d::ReplaySpan& s){
        auto& self=*static_cast<Fixture*>(context);if(s.kind!=d::ReplaySpan::Curve&&s.kind!=d::ReplaySpan::Terminal)return true;
        self.spans.push_back(s);self.starts.push_back(uint32_t(self.vertices.size()));
        return s.chords([&](float ax,float ay,float bx,float by,float a,float b){auto chord=oldQuad(ax,ay,bx,by,a,b,self.tx,self.ty);self.vertices.insert(self.vertices.end(),chord.begin(),chord.end());return true;});
    }
    Fixture(uint64_t seed,uint32_t count){
        std::mt19937_64 rng(seed);source.key.doc[0]=uint8_t(seed);source.key.id=42;source.key.geometry=3;source.durable=5;source.samples=count;
        brush.radiusWorld=float(1+rng()%100)/10;tx=seed%2?8.5:0;ty=seed%3?-3.5:0;
        check(d::wire::header(brush,tx,ty,source.header),"header");
        d::SourceDigest hash;hash.update(source.header);auto decoder=d::CanonicalStream::create(brush).value();
        double x=-20,y=12,t=1;
        for(uint32_t i=0;i<count;++i){if(i%7){x+=double(int(rng()%31)-15)/8;y+=double(int(rng()%31)-15)/8;}if(i%11)t+=.003;
            input::RawInputPoint point{{x,y},t,float(rng()%101)/100,0,0};std::array<uint8_t,36> bytes{};
            check(d::wire::samples(std::span(&point,1),bytes),"encode");hash.update(bytes);raw.insert(raw.end(),bytes.begin(),bytes.end());
            check(decoder.append(std::span(&point,1),this,emit),"reference append");}
        check(decoder.finish(this,emit),"reference finish");starts.push_back(uint32_t(vertices.size()));source.key.digest=hash.finish();
    }
    auto reader(size_t chunk=64){return [this,chunk,offset=size_t(0)](std::span<uint8_t> buffer)mutable{
        auto n=std::min({raw.size()-offset,buffer.size(),chunk*d::wire::sampleBytes});std::copy_n(raw.begin()+offset,n,buffer.begin());offset+=n;return n;};}
};
static uint64_t ranges=0,packets=0,vertices=0;
static void verify(sp::Cache::Ready& ready,Fixture& f,sp::Stats& stats,uint64_t seed,int iterations){
    d::SourceDigest h;h.update(std::span(reinterpret_cast<const uint8_t*>(f.vertices.data()),f.vertices.size()*sizeof(sp::V1Vertex)));
    check(ready.manifest.key.mesh==h.finish()&&ready.manifest.root.vertices==f.vertices.size()&&ready.manifest.root.count==f.spans.size(),"exact mesh digest/count");
    std::mt19937_64 rng(seed);for(int i=0;i<iterations;++i){
        uint32_t first=uint32_t(rng()%f.spans.size()),n=uint32_t(std::min<size_t>(1+rng()%128,f.spans.size()-first));sp::PacketRange out;
        auto work=sp::directAtomic(ready.file,ready.manifest,first,n,stats,noStop,out);check(out.count==n&&work.pages<=20,"bounded range");++ranges;
        for(uint32_t j=0;j<n;++j){const auto& packet=out.packets[j];const auto k=first+j;sp::VertexPacket actual;
            check(packet.span.ordinal==k&&packet.vertices.first==f.starts[k]&&packet.vertices.count==f.starts[k+1]-f.starts[k],"packet extent");
            check(sp::materialize(packet,f.tx,f.ty,actual)&&actual.count==packet.vertices.count,"materialize");
            check(std::memcmp(actual.vertices.data(),f.vertices.data()+f.starts[k],actual.count*sizeof(sp::V1Vertex))==0,"vertex bytes");
            sp::InstancePacket instances{};check(sp::materializeInstances(packet,f.tx,f.ty,instances)&&instances.count*6==actual.count,"compact instance count");
            for(uint32_t c=0;c<instances.count;++c){const auto& v=f.vertices[f.starts[k]+6*c];const sp::ChordInstance expected{v.x,v.y,v.len,v.radius,v.endRadius,v.dirX,v.dirY};
                check(std::memcmp(&instances.chords[c],&expected,sizeof(expected))==0,"compact instance exact fields");}
            sp::InstancePacket invalidInstances{};invalidInstances.count=123;auto invalid=packet;invalid.box={0,0,0,0};
            check(!sp::materializeInstances(invalid,f.tx,f.ty,invalidInstances)&&invalidInstances.count==123,"compact invalid bounds atomic");
            sp::VertexPacket rejected;rejected.count=123;auto bad=packet;bad.vertices.count+=6;
            check(!sp::materialize(bad,f.tx,f.ty,rejected)&&rejected.count==123,"bad extent atomic");
            bad=packet;bad.box={0,0,0,0};check(!sp::materialize(bad,f.tx,f.ty,rejected)&&rejected.count==123,"bad bounds atomic");
            bad=packet;bad.span.curve.c.x=std::numeric_limits<double>::quiet_NaN();if(bad.span.kind==d::ReplaySpan::Curve)check(!sp::materialize(bad,f.tx,f.ty,rejected),"bad coefficients");
            ++packets;vertices+=actual.count;
        }
    }
}
static void inlinePackets(){Temp dir;sp::Stats stats;sp::Cache cache(stats);check(cache.init(dir.path),"inline ref cache");uint64_t exact=0;
    for(unsigned i=0;i<256;++i){Fixture f(901+i,1+i%sp::inlineSampleLimit);auto reader=f.reader(1+i%8);sp::InlinePackets in{};
        sp::replayInline(f.source,stats,noStop,reader,in);auto fileReader=f.reader();auto ready=cache.createVerified(f.source,noStop,fileReader);check(bool(ready)&&in.count==ready->manifest.root.count,"inline exact count");
        for(uint32_t first=0;first<in.count;++first){sp::PacketRange a{},b{};auto n=in.count-first;
            sp::directInline(in,first,n,noStop,a);sp::directAtomic(ready->file,ready->manifest,first,n,stats,noStop,b);
            for(uint32_t j=0;j<n;++j){std::array<uint8_t,sp::packetBytes> x{},y{};sp::putPacket(x.data(),a.packets[j]);sp::putPacket(y.data(),b.packets[j]);
                check(x==y,"inline vs file exact wire");sp::VertexPacket vertices{};check(sp::materialize(a.packets[j],f.tx,f.ty,vertices)&&std::memcmp(vertices.vertices.data(),f.vertices.data()+f.starts[first+j],vertices.count*sizeof(sp::V1Vertex))==0,"inline exact old vertices");++exact;}
        }
        auto bad=f.source;bad.key.digest[0]^=1;auto r=f.reader();sp::InlinePackets unchanged{};unchanged.count=999;
        try{sp::replayInline(bad,stats,noStop,r,unchanged);check(false,"bad digest inline accepted");}catch(sp::Failure e){check(e==sp::Failure::Invalid&&unchanged.count==999,"bad digest atomic");}
        auto cancel=[](){return true;};auto r2=f.reader();try{sp::replayInline(f.source,stats,cancel,r2,unchanged);check(false,"cancelled inline accepted");}catch(sp::Failure e){check(e==sp::Failure::Cancelled&&unchanged.count==999,"cancel atomic");}
        sp::PacketRange out{};out.count=999;try{sp::directInline(in,in.count,1,noStop,out);check(false,"invalid inline range accepted");}catch(sp::Failure e){check(e==sp::Failure::Invalid&&out.count==999,"inline invalid range atomic");}
    }
    std::printf("PASS inline verified 256 randomized 1..8-sample records, %llu exact file-wire/legacy-vertex comparisons, digest/cancel/range refusal atomic\n",(unsigned long long)exact);
}
static void randomized(int seeds){Temp dir;sp::Stats stats;sp::Cache cache(stats);check(cache.init(dir.path),"cache");
    for(int i=0;i<seeds;++i){Fixture f(i+1,1+uint32_t(i*7919%6000));auto reader=f.reader(1+(i*13)%64);auto ready=cache.createVerified(f.source,noStop,reader);check(bool(ready),"source build");verify(*ready,f,stats,i,60);ready.reset();cache.close();check(cache.init(dir.path),"reopen");const auto raw=stats.rawSamples.load();ready=cache.lookupVerified(f.source);check(bool(ready),"source-only lookup");verify(*ready,f,stats,i+1000,40);check(stats.rawSamples==raw,"no replay on warm seek");}
    std::printf("PASS seeds=%d ranges=%llu exact_packets=%llu exact_vertices=%llu compact_instance_fields=exact peak_disk=%llu\n",seeds,(unsigned long long)ranges,(unsigned long long)packets,(unsigned long long)vertices,(unsigned long long)stats.peakBytes.load());
}
static void faults(){Temp dir;sp::Stats stats;sp::Cache cache(stats);check(cache.init(dir.path),"cache");Fixture f(99,4097);auto create=[&]{auto reader=f.reader();return cache.createVerified(f.source,noStop,reader);};
    auto ready=create();check(bool(ready),"good build");ready.reset();
    for(int i=0;i<7;++i){auto bad=f.source;switch(i){case 0:bad.key.doc[0]^=1;break;case 1:++bad.key.id;break;case 2:++bad.key.geometry;break;case 3:bad.key.digest[0]^=1;break;case 4:bad.key.mesh[0]=1;break;case 5:++bad.samples;break;case 6:bad.durable=4;break;}check(!cache.lookupVerified(bad),"identity mismatch");}
    ready=cache.lookupVerified(f.source);check(bool(ready),"valid after identity failures");sp::PacketRange out;out.count=42;
    try{sp::directAtomic(ready->file,ready->manifest,UINT32_MAX,1,stats,noStop,out);check(false,"invalid extent");}catch(sp::Failure why){check(why==sp::Failure::Invalid&&out.count==42,"invalid extent atomic");}
    for(int i=1;i<=40;++i){int polls=0;auto cancel=[&]{return ++polls>=i;};out.count=42;try{sp::directAtomic(ready->file,ready->manifest,63,128,stats,cancel,out);check(false,"cancel read");}catch(sp::Failure why){check(why==sp::Failure::Cancelled&&out.count==42,"cancel atomic");}}
    // Corrupt a later leaf: no earlier valid prefix can reach the caller.
    char filename[64];std::snprintf(filename,sizeof filename,"/ip-spans-v1/saved-%03zu.ipv",sp::Cache::slotFor(f.source.key));auto path=std::string(dir.path)+filename;
    int fd=open(path.c_str(),O_RDWR);check(fd>=0,"open leaf");uint8_t byte=0;auto pos=off_t(2*sp::pageBytes+8000);check(pread(fd,&byte,1,pos)==1,"read byte");byte^=1;check(pwrite(fd,&byte,1,pos)==1,"write byte");close(fd);
    out.count=42;try{sp::directAtomic(ready->file,ready->manifest,0,128,stats,noStop,out);check(false,"late corruption");}catch(sp::Failure why){check(why==sp::Failure::Invalid&&out.count==42,"late corruption atomic");}ready.reset();cache.invalidate(sp::Cache::slotFor(f.source.key));
    for(int i=0;i<6;++i){auto bad=f.source;auto original=f.raw;switch(i){case 0:f.raw.resize(f.raw.size()-36);break;case 1:f.raw.insert(f.raw.end(),36,0);break;case 2:f.raw.back()^=1;break;case 3:bad.key.digest[0]^=1;break;case 4:bad.header[0]^=1;break;case 5:bad.key.mesh[0]=1;break;}
        auto reader=f.reader();check(!cache.createVerified(bad,noStop,reader),"bad canonical rejected");f.raw=std::move(original);check(!cache.lookupVerified(f.source),"no partial publish");}
    for(int i=1;i<=40;++i){int polls=0;auto cancel=[&]{return ++polls>=i;};auto reader=f.reader();check(!cache.createVerified(f.source,cancel,reader)&&!cache.lookupVerified(f.source),"cancel build atomic");}
    check(bool(create()),"recovery");std::puts("PASS identity/extent, 40 cancelled range reads, late leaf corruption, short/excess/late-corrupt source, digest/header/mesh mismatches, 40 cancelled builds, recovery");
}
static void associative(){Temp dir;sp::Stats stats;sp::Cache cache(stats,sp::pagedCacheBudget,true);check(cache.init(dir.path),"production cache");Fixture f(101,128);
    std::vector<sp::VerifiedSource> keys;const auto bucket=cache.bucket(f.source.key);
    for(int64_t id=1;keys.size()<9;++id){auto src=f.source;src.key.id=id;if(cache.bucket(src.key)==bucket)keys.push_back(src);}
    for(size_t i=0;i<8;++i){auto r=f.reader();check(bool(cache.createVerified(keys[i],noStop,r)),"colliding record retained");}
    cache.close();check(cache.init(dir.path),"production reopen");
    for(size_t i=0;i<8;++i)check(bool(cache.lookupVerified(keys[i])),"eight colliding durable entries");
    auto r=f.reader();check(bool(cache.createVerified(keys[8],noStop,r)),"ninth entry");
    check(!cache.lookupVerified(keys[0]),"least recent evicted");for(size_t i=1;i<9;++i)check(bool(cache.lookupVerified(keys[i])),"other colliding entries retained");
    std::puts("PASS production eight-way persistent cache: collision retention, durable reopen, LRU eviction");
}
static void scale(bool large=false){Temp dir;sp::Stats stats;sp::Cache cache(stats,large?sp::pagedCacheBudget:sp::diskCeiling);check(cache.init(dir.path),"cache");sp::VerifiedSource src{};src.key.id=1;src.key.geometry=1;src.durable=1;src.samples=large?300000:100000;d::Brush brush{};check(d::wire::header(brush,0,0,src.header),"header");
    auto makeReader=[&]{return [&,offset=uint32_t(0)](std::span<uint8_t> bytes)mutable{const auto n=std::min<size_t>(src.samples-offset,bytes.size()/36);if(!n)return size_t(0);std::array<input::RawInputPoint,64> points{};for(size_t i=0;i<n;++i){double k=double(offset+i);points[i]={{k,0},1+k*.003,.5f,0,0};}check(d::wire::samples(std::span(points).first(n),bytes.first(n*36)),"generated wire");offset+=uint32_t(n);return n*36;};};
    d::SourceDigest hash;hash.update(src.header);std::array<uint8_t,64*36> chunk{};auto hashReader=makeReader();for(size_t n;(n=hashReader(chunk));)hash.update(std::span(chunk).first(n));src.key.digest=hash.finish();
    auto reader=makeReader();auto start=sp::Clock::now();auto ready=cache.createVerified(src,noStop,reader);check(bool(ready),"generated source build");auto ns=sp::elapsed(start);sp::PacketRange range{};const auto before=stats.rawSamples.load();start=sp::Clock::now();auto w=sp::directAtomic(ready->file,ready->manifest,ready->manifest.root.count-128,128,stats,noStop,range);auto readNs=sp::elapsed(start);check(stats.rawSamples==before&&range.count==128,"direct no replay");
    if(large)check(stats.bytes.load()>sp::diskCeiling,"cross old per-record file ceiling");
    std::printf("PASS generated samples=%u (no raw history or mesh), disk=%llu build_ms=%.3f direct128_us=%.3f pages=%u\n",src.samples,(unsigned long long)stats.bytes.load(),ns/1e6,readNs/1e3,w.pages);
}
// This separate SQLite fixture is not the Android canonical schema. It
// exercises the connected native interfaces with actual bounded row reads;
// full-history reference fixtures are used ONLY by the oracle.
static void storagePipeline(){
    namespace ix=tablet::spatial;
    Temp dir;sqlite3* db=nullptr;check(sqlite3_open((std::string(dir.path)+"/source.sqlite").c_str(),&db)==SQLITE_OK,"source sqlite");
    auto sql=[&](const char* command){check(sqlite3_exec(db,command,nullptr,nullptr,nullptr)==SQLITE_OK,"sql fixture");};
    sql("CREATE TABLE source(id INTEGER, chunk INTEGER, payload BLOB, PRIMARY KEY(id,chunk)); CREATE TABLE metadata(id INTEGER PRIMARY KEY, samples INTEGER, header BLOB, digest BLOB); CREATE TABLE revision(value INTEGER); INSERT INTO revision VALUES(5);");
    struct Statement {sqlite3_stmt* p=nullptr;~Statement(){sqlite3_finalize(p);}};
    auto prepare=[&](Statement& statement,const char* command){check(sqlite3_prepare_v2(db,command,-1,&statement.p,nullptr)==SQLITE_OK,"prepare");};
    constexpr int strokes=12;std::vector<Fixture> oracle;oracle.reserve(strokes);d::SourceDigest generationHash;
    ix::GenerationIdentity identity{};identity.document[0]=77;identity.revision=5;
    sql("BEGIN");for(int i=0;i<strokes;++i){oracle.emplace_back(123+i,4097+i*17);auto& f=oracle.back();f.source.key.doc=identity.document;f.source.key.id=i+1;
        Statement m;prepare(m,"INSERT INTO metadata VALUES(?,?,?,?)");sqlite3_bind_int(m.p,1,i+1);sqlite3_bind_int(m.p,2,int(f.source.samples));sqlite3_bind_blob(m.p,3,f.source.header.data(),int(f.source.header.size()),SQLITE_TRANSIENT);sqlite3_bind_blob(m.p,4,f.source.key.digest.data(),int(f.source.key.digest.size()),SQLITE_TRANSIENT);check(sqlite3_step(m.p)==SQLITE_DONE,"metadata insert");generationHash.update(f.source.key.digest);
        Statement s;prepare(s,"INSERT INTO source VALUES(?,?,?)");for(size_t offset=0,j=0;offset<f.raw.size();++j){size_t n=std::min(size_t(64*d::wire::sampleBytes),f.raw.size()-offset);sqlite3_bind_int(s.p,1,i+1);sqlite3_bind_int(s.p,2,int(j));sqlite3_bind_blob(s.p,3,f.raw.data()+offset,int(n),SQLITE_TRANSIENT);check(sqlite3_step(s.p)==SQLITE_DONE,"chunk insert");sqlite3_reset(s.p);sqlite3_clear_bindings(s.p);offset+=n;}}
    sql("COMMIT");identity.source=generationHash.finish();
    for(auto& f:oracle){f.raw.clear();f.raw.shrink_to_fit();} // no consumer-side sample history
    auto meta=[&](int id){Statement s;prepare(s,"SELECT samples,header,digest FROM metadata WHERE id=? AND (SELECT value FROM revision)=?");sqlite3_bind_int(s.p,1,id);sqlite3_bind_int64(s.p,2,identity.revision);if(sqlite3_step(s.p)!=SQLITE_ROW)throw sp::Failure::Invalid;sp::VerifiedSource src{};src.key.doc=identity.document;src.key.id=id;src.key.geometry=3;src.durable=identity.revision;src.samples=uint32_t(sqlite3_column_int(s.p,0));check(sqlite3_column_bytes(s.p,1)==int(src.header.size())&&sqlite3_column_bytes(s.p,2)==int(src.key.digest.size()),"metadata size");std::memcpy(src.header.data(),sqlite3_column_blob(s.p,1),src.header.size());std::memcpy(src.key.digest.data(),sqlite3_column_blob(s.p,2),src.key.digest.size());return src;};
    auto read=[&](Statement& s,int id){prepare(s,"SELECT chunk,payload FROM source WHERE id=? ORDER BY chunk");sqlite3_bind_int(s.p,1,id);return [&s,j=0](std::span<uint8_t> dest)mutable->size_t{int rc=sqlite3_step(s.p);if(rc==SQLITE_DONE)return 0;if(rc!=SQLITE_ROW||sqlite3_column_int(s.p,0)!=j++)throw sp::Failure::Invalid;int n=sqlite3_column_bytes(s.p,1);if(n<=0||size_t(n)>dest.size())throw sp::Failure::Invalid;std::memcpy(dest.data(),sqlite3_column_blob(s.p,1),size_t(n));return size_t(n);};};
    ix::host::SqliteBacking backing(std::string(dir.path)+"/pages.sqlite");ix::Stats indexStats;sp::Stats stats;sp::GlobalCatalog catalog(indexStats,backing);sp::Cache cache(stats);check(cache.init(dir.path),"cache");
    auto enumerate=[&](auto emit){for(int id=strokes;id>0;--id){auto source=meta(id);emit(id,source.key.geometry,[&](auto group){Statement s;auto reader=read(s,id);return sp::verifiedGroups(source,stats,noStop,reader,group);});}return true;};
    sql("BEGIN");check(catalog.rebuild(identity,strokes,noStop,enumerate),"canonical group rebuild");sql("COMMIT");catalog.reset();check(catalog.open(identity,noStop),"global reopen");
    std::vector<sp::Group> groups(catalog.groups());size_t n=0;check(catalog.query(identity,{-1e6,-1e6,1e6,1e6},groups,n,noStop)==sp::GlobalCatalog::Result::Ok&&n==groups.size(),"global all query");
    uint64_t exact=0,vertices=0;int prior=strokes+1;uint32_t ordinal=0;std::optional<sp::Cache::Ready> ready;
    sql("BEGIN");for(const auto& g:groups){int id=int(g.id);auto src=meta(id);if(id!=prior){check(id==prior-1&&g.first==0,"linked order");prior=id;ordinal=0;ready.reset();Statement s;auto reader=read(s,id);ready=cache.createVerified(src,noStop,reader);check(bool(ready),"storage-only materialization build");}check(ordinal==g.first,"ordinal continuity");ordinal+=g.count;
        sp::PacketRange packets{};sp::directAtomic(ready->file,ready->manifest,g.first,g.count,stats,noStop,packets);auto& f=oracle[size_t(id-1)];
        for(uint32_t i=0;i<packets.count;++i){const auto& p=packets.packets[i];sp::VertexPacket vertex{};check(sp::encloses(g.box,sp::outward(p.box)),"global bound encloses descriptor");check(sp::materialize(p,f.tx,f.ty,vertex)&&std::memcmp(vertex.vertices.data(),f.vertices.data()+f.starts[g.first+i],vertex.count*sizeof(sp::V1Vertex))==0,"exact storage vertex");++exact;vertices+=vertex.count;}}
    sql("COMMIT");check(prior==1,"all strokes");
    // A view query returns only intersecting groups, in the same linked order.
    for(int i=0;i<200;++i){ix::Window window{double(i%50-25),double(i%13-6),double(i%50-20),double(i%13-1)};std::vector<sp::Group> expected;for(auto g:groups)if(window.hits(g.box))expected.push_back(g);std::vector<sp::Group> selected(expected.size());size_t count=0;check(catalog.query(identity,window,selected,count,noStop)==sp::GlobalCatalog::Result::Ok&&count==expected.size()&&selected==expected,"viewport exact group subset");}
    sql("UPDATE revision SET value=6");try{(void)meta(1);check(false,"stale metadata");}catch(sp::Failure f){check(f==sp::Failure::Invalid,"stale metadata rejected");}
    sql("UPDATE revision SET value=5; DELETE FROM source WHERE id=1 AND chunk=1;");check(!catalog.rebuild(identity,strokes,noStop,enumerate),"missing canonical chunk rejected");check(catalog.open(identity,noStop),"old derived generation rollback (not proof of canonical integrity)");
    check(sqlite3_close(db)==SQLITE_OK,"close source sqlite");std::printf("PASS SQLite canonical fixture strokes=%d groups=%zu exact_packets=%llu exact_vertices=%llu viewport_queries=200 stale_revision/missing_chunk rejected\n",strokes,n,(unsigned long long)exact,(unsigned long long)vertices);
}
int main(int argc,char** argv){if(argc>1&&std::string_view(argv[1])=="inline")inlinePackets();else if(argc>1&&std::string_view(argv[1])=="faults")faults();else if(argc>1&&std::string_view(argv[1])=="scale")scale();else if(argc>1&&std::string_view(argv[1])=="large-cache")scale(true);else if(argc>1&&std::string_view(argv[1])=="associative")associative();else if(argc>1&&std::string_view(argv[1])=="pipeline")storagePipeline();else randomized(argc>1?std::atoi(argv[1]):64);}
