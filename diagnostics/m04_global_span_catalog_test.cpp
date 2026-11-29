#include "m04_sqlite_page_backing.hpp"
#include "tablet/global_span_catalog.hpp"
#include <random>
#include <map>
#include <cstdio>
using namespace engine::tablet;
using namespace engine::tablet::spans;
using spatial::GenerationIdentity;using StrokeId=spatial::Key;using spatial::Window;
using spatial::host::SqliteBacking;
static auto noStop=[](){return false;};
static void check(bool b,const char* why){if(!b){std::fprintf(stderr,"FAIL %s\n",why);std::abort();}}
struct Temp {char path[64]="/tmp/ip-global-XXXXXX";Temp(){check(mkdtemp(path)!=nullptr,"temp");}~Temp(){std::filesystem::remove_all(path);}std::string file()const{return std::string(path)+"/pages.sqlite";}};
struct Scene {std::vector<StrokeId> order;std::map<StrokeId,std::vector<Group>> rows;int64_t rev=1;
    GenerationIdentity identity()const{GenerationIdentity i{};i.document[0]=71;i.revision=rev;engine::document::SourceDigest h;for(auto k:order){for(const auto& g:rows.at(k)){h.update(std::span(reinterpret_cast<const uint8_t*>(&g.id),sizeof(g.id)));h.update(std::span(reinterpret_cast<const uint8_t*>(&g.geometry),sizeof(g.geometry)));h.update(std::span(reinterpret_cast<const uint8_t*>(&g.first),sizeof(g.first)));h.update(std::span(reinterpret_cast<const uint8_t*>(&g.count),sizeof(g.count)));h.update(std::span(reinterpret_cast<const uint8_t*>(&g.box),sizeof(g.box)));}}i.source=h.finish();return i;}
};
static std::vector<Group> makeRows(StrokeId k,int64_t rev,float x){return {{{x,0,x+2,2},k,rev,0,64},{{x,100,x+3,104},k,rev,64,8}};}
static Scene scene(size_t n,bool shuffle){Scene s;for(size_t i=0;i<n;++i){StrokeId k=StrokeId(i+1);s.order.push_back(k);s.rows[k]=makeRows(k,1,float(i*4));}if(shuffle){std::mt19937_64 r(1939);std::shuffle(s.order.begin(),s.order.end(),r);}return s;}
static StrokeGroups stroke(const std::vector<Group>& g){return {g[0].id,g[0].geometry,g.back().first+g.back().count,g};}
static bool build(GlobalCatalog& c,const Scene& s){auto enumerate=[&](auto emit){for(auto k:s.order)emit(k,s.rows.at(k)[0].geometry,[&](auto group){for(const auto& g:s.rows.at(k))group(g);return s.rows.at(k).back().first+s.rows.at(k).back().count;});return true;};return c.rebuild(s.identity(),s.order.size(),noStop,enumerate);}
static uint64_t queries=0;
static void compare(GlobalCatalog& c,const Scene& s,Window win){std::vector<Group> expected;for(auto k:s.order)for(auto g:s.rows.at(k))if(win.hits(g.box))expected.push_back(g);std::vector<Group> actual(expected.size()+1);size_t n=0;check(c.query(s.identity(),win,actual,n,noStop)==GlobalCatalog::Result::Ok&&n==expected.size()&&std::equal(expected.begin(),expected.end(),actual.begin()),"ordered group oracle");++queries;}
static bool edit(GlobalCatalog& c,Scene& s,std::mt19937_64& rng,StrokeId& next){auto before=s.identity();auto k=s.order[rng()%s.order.size()];auto old=s.rows.at(k);auto op=rng()%3;++s.rev;auto added=makeRows(op==1?next++:k,s.rev,old[0].box.minX+1);if(op==0&&s.order.size()>10){s.rows.erase(k);s.order.erase(std::find(s.order.begin(),s.order.end(),k));auto f=[&](auto& e){e.remove(stroke(old));};return c.edit(before,s.identity(),s.order.back(),noStop,f);}if(op==1){s.rows[added[0].id]=added;s.order.insert(std::find(s.order.begin(),s.order.end(),k)+1,added[0].id);auto f=[&](auto& e){e.insertAfter(k,stroke(added));};return c.edit(before,s.identity(),s.order.back(),noStop,f);}s.rows[k]=added;auto f=[&](auto& e){e.replace(stroke(old),stroke(added));};return c.edit(before,s.identity(),s.order.back(),noStop,f);}
static void randomTests(int seeds){for(int seed=1;seed<=seeds;++seed){Temp tmp;SqliteBacking b(tmp.file());spatial::Stats st;GlobalCatalog c(st,b);auto s=scene(777,true);check(build(c,s),"build");std::mt19937_64 rng(seed);StrokeId next=778;for(int j=0;j<100;++j){check(edit(c,s,rng,next),"local edit");double x=double(rng()%3100);compare(c,s,{x,-1,x+257,3});compare(c,s,{x,98,x+257,106});if(j%10==0){c.reset();check(c.open(s.identity(),noStop),"reopen");compare(c,s,{-1e6,-1e6,1e6,1e6});}}check(b.peakFileBytes<=spatial::diskLimit,"observed quota");c.reset();check(st.dynamicBytes==0,"release");}std::printf("PASS seeds=%d local_edits=%d ordered_group_queries=%llu reopens=%d\n",seeds,seeds*100,(unsigned long long)queries,seeds*10);}
static void faults(){Temp tmp;SqliteBacking b(tmp.file());spatial::Stats st;GlobalCatalog c(st,b);auto s=scene(700,true);auto before=s.identity();check(build(c,s),"build");std::array<Group,1> out{};out[0].id=9999;size_t n=99;check(c.query(before,{-1e6,-1e6,1e6,1e6},out,n,noStop)==GlobalCatalog::Result::Overflow&&n==0&&out[0].id==9999,"overflow atomic");for(int j=1;j<=20;++j){int calls=0;auto stop=[&]{return ++calls>=j;};check(c.query(before,{-1e6,-1e6,1e6,1e6},out,n,stop)!=GlobalCatalog::Result::Ok&&n==0&&out[0].id==9999,"cancel atomic");}
    auto k=s.order[2];auto old=s.rows.at(k);auto updated=s;updated.rev++;auto added=makeRows(k,updated.rev,4000);updated.rows[k]=added;auto after=updated.identity();auto f=[&](auto& e){e.replace(stroke(old),stroke(added));};
    for(int j=0;j<10;++j){b.failAfter=j;b.failCommit=true;check(!c.edit(before,after,s.order.back(),noStop,f)&&!c.ready(),"write rollback");b.failAfter=-1;b.failCommit=false;check(c.open(before,noStop),"old restored");compare(c,s,{-1e6,-1e6,1e6,1e6});}
    for(int j=1;j<=20;++j){int calls=0;auto stop=[&]{return ++calls>=j;};check(!c.edit(before,after,s.order.back(),stop,f)&&!c.ready(),"cancel rollback");check(c.open(before,noStop),"old after cancel");}
    auto wrong=before;wrong.source[0]^=1;check(!c.edit(wrong,after,s.order.back(),noStop,f)&&c.ready(),"stale edit");auto bad=old;bad[0].box.minX-=1;auto badEdit=[&](auto& e){e.replace(stroke(bad),stroke(added));};check(!c.edit(before,after,s.order.back(),noStop,badEdit),"wrong old extent");check(c.open(before,noStop),"rollback wrong extent");auto truncated=old;truncated.pop_back();auto truncatedEdit=[&](auto& e){e.replace(stroke(truncated),stroke(added));};check(!c.edit(before,after,s.order.back(),noStop,truncatedEdit),"truncated old coverage");check(c.open(before,noStop),"rollback truncated extent");check(c.edit(before,after,s.order.back(),noStop,f),"valid edit");compare(c,updated,{-1e6,-1e6,1e6,1e6});c.reset();auto state=b.load();check(bool(state),"manifest");b.corruptPage(state->spatialRoot,false);check(!c.open(after,noStop),"crc corrupt");check(build(c,updated),"recover");std::puts("PASS overflow/cancellation atomicity, 10 failed writes/commits, 20 cancelled edits, stale edit, wrong old bounds, truncated old coverage, CRC corruption and rebuild");}
static void scale(){for(size_t n:{1000,10000,100000}){Temp tmp;SqliteBacking b(tmp.file());spatial::Stats st;GlobalCatalog c(st,b);auto s=scene(n,false);auto start=spatial::Clock::now();check(build(c,s),"scale build");auto buildNs=spatial::elapsed(start);c.reset();start=spatial::Clock::now();check(c.open(s.identity(),noStop),"scale reopen");auto reopen=spatial::elapsed(start);auto writes=b.writes;auto before=s.identity();auto old=s.rows.at(1);++s.rev;auto updated=makeRows(1,s.rev,3);s.rows[1]=updated;auto f=[&](auto& e){e.replace(stroke(old),stroke(updated));};check(c.edit(before,s.identity(),s.order.back(),noStop,f),"scale edit");auto changed=b.writes-writes;check(changed<64,"local write bound");compare(c,s,{0,-1,200,5});std::printf("N=%zu groups=%llu native_bytes=%llu sqlite_bytes=%llu observed_peak=%llu build_ms=%.3f reopen_ms=%.3f edit_pages=%llu\n",n,(unsigned long long)c.groups(),(unsigned long long)st.diskBytes.load(),(unsigned long long)b.fileBytes(),(unsigned long long)b.peakFileBytes,buildNs/1e6,reopen/1e6,(unsigned long long)changed);}}
static void millionCapacity(){Temp tmp;SqliteBacking backing(tmp.file());spatial::Stats st;GlobalCatalog c(st,backing,nullptr,8ull<<20);auto initial=scene(50,false);check(build(c,initial),"baseline");auto before=initial.identity(),target=before;++target.revision;target.source[0]^=1;size_t generated=0;
    constexpr StrokeId count=1000000;
    auto row=[](StrokeId k,int64_t rev=2){float x=float(k*4);return Group{{x,0,x+2,2},k,rev,0,1};};
    auto enumerate=[&](auto emit){for(StrokeId k=1;k<=count;++k){++generated;emit(k,2,[&](auto group){group(row(k));return 1u;});}return true;};
    auto start=spatial::Clock::now();check(c.rebuild(target,count,noStop,enumerate)&&c.ready()&&generated==count,"million build");auto buildNs=spatial::elapsed(start);
    c.reset();start=spatial::Clock::now();check(c.open(target,noStop),"million reopen");auto openNs=spatial::elapsed(start);
    auto checkWindow=[&](StrokeId k){std::array<Group,8> out{};size_t n=0;auto x=double(k*4);check(c.query(target,{x,0,x+2,2},out,n,noStop)==GlobalCatalog::Result::Ok&&n==1&&out[0]==row(k),"million exact query");};
    std::mt19937_64 rng(9292);for(int i=0;i<500;++i)checkWindow(1+StrokeId(rng()%count));checkWindow(1);checkWindow(count);
    auto old=row(count/2),updated=old;updated.geometry=3;updated.box.minY=10;updated.box.maxY=12;auto after=target;++after.revision;after.source[0]^=3;
    auto editFn=[&](auto& e){e.replace({old.id,old.geometry,1,std::span(&old,1)},{updated.id,updated.geometry,1,std::span(&updated,1)});};auto writes=backing.writes;
    check(c.edit(target,after,count,noStop,editFn),"million edit");auto editPages=backing.writes-writes;check(editPages<64,"million local pages");
    std::array<Group,8> out{};size_t n=0;check(c.query(after,{old.box.minX,10,old.box.maxX,12},out,n,noStop)==GlobalCatalog::Result::Ok&&n==1&&out[0]==updated,"million updated query");
    check(c.query(after,{old.box.minX,0,old.box.maxX,2},out,n,noStop)==GlobalCatalog::Result::Ok&&n==0,"million stale bounds absent");
    c.reset();check(c.open(after,noStop),"million edited reopen");check(c.query(after,{old.box.minX,10,old.box.maxX,12},out,n,noStop)==GlobalCatalog::Result::Ok&&n==1&&out[0]==updated,"million durable edit");
    check(st.dynamicPeak<=8ull<<20&&backing.peakFileBytes<=spatial::diskLimit,"million observed limits");
    std::printf("PASS sparse million strokes=%zu groups=%llu native_bytes=%llu sqlite_bytes=%llu observed_peak=%llu dynamic_peak=%llu build_ms=%.3f reopen_ms=%.3f edit_pages=%llu exact_queries=505\n",generated,(unsigned long long)c.groups(),(unsigned long long)st.diskBytes.load(),(unsigned long long)backing.fileBytes(),(unsigned long long)backing.peakFileBytes,(unsigned long long)st.dynamicPeak.load(),buildNs/1e6,openNs/1e6,(unsigned long long)editPages);
    auto tooBig=after;++tooBig.revision;tooBig.source[0]^=7;generated=0;
    check(!c.rebuild(tooBig,2000000,noStop,enumerate)&&!c.ready()&&generated==0,"impossible minimum capacity preflight");check(c.open(after,noStop),"old generation after capacity rejection");
    c.reset();check(st.dynamicBytes==0,"million scratch released");
}
// CRC-valid semantic corruption must not be confused with an I/O failure.
static void semanticFaults(){Temp tmp;SqliteBacking b(tmp.file());spatial::Stats st;GlobalCatalog c(st,b);auto s=scene(100,true);auto id=s.identity();
    for(int variant=0;variant<5;++variant){check(build(c,s),"semantic baseline");c.reset();auto m=b.load();check(bool(m),"manifest");auto pageId=variant<3?m->spatialRoot:variant==3?m->sequenceRoot:m->locatorRoot;spatial::Page p{};b.get(pageId,p);check(p.valid()&&p.compact(),"compact page");
        if(variant<3){check(p.kind==spatial::SpanLeaf,"single span leaf");size_t a=0,z=0;bool found=false;for(size_t i=0;i<p.count&&!found;++i)for(size_t j=i+1;j<p.count&&!found;++j)if(p.record(i).key==p.record(j).key){a=i;z=j;found=true;}check(found,"paired groups");auto r=p.record(z);auto g=p.geometryAt(z);if(variant==0)r.value=(p.record(a).value&0xffffffff00000000ULL)|(r.value&0xffffffffULL);else if(variant==1)r.value=(r.value&0xffffffff00000000ULL)|1;else r.key=1001;p.setPacked(z,r,g);
        }else if(variant==3){check(p.kind==spatial::SequenceLeaf,"sequence leaf");auto r=p.record(1);r.key=p.record(0).key;p.setPacked(1,r);}
        else{check(p.kind==spatial::LocatorLeaf,"locator leaf");auto r=p.record(1);r.key=1001;p.setPacked(p.count-1,r);}
        p.checksum=p.digest();check(p.valid(),"semantic mutation has valid CRC and structure");b.begin(false);b.put(pageId,p);b.commit(*m);check(!c.open(id,noStop)&&!c.ready(),"semantic reopen rejects");}
    check(build(c,s),"semantic rebuild");compare(c,s,{-1e6,-1e6,1e6,1e6});std::puts("PASS CRC-valid span overlap/gap/unknown ID, sequence duplicate and locator mismatch rejected");
}
// Permutation generated without a document-sized oracle. The inverse of
// 48271 modulo 1,000,000 is computed independently by extended Euclid.
static void shuffledMillion(){Temp tmp;SqliteBacking b(tmp.file());spatial::Stats st;GlobalCatalog c(st,b,nullptr,8ull<<20);constexpr StrokeId n=1000000,m=48271;StrokeId inv=1;while((inv*m)%n!=1)++inv;
    GenerationIdentity id{};id.document[0]=19;id.revision=1;id.source[0]=43;
    auto row=[](StrokeId k){float x=float(k*4);return Group{{x,0,x+2,2},k,1,0,1};};
    auto enumerate=[&](auto emit){for(StrokeId rank=0;rank<n;++rank){auto k=(rank*m)%n+1;emit(k,1,[&](auto add){add(row(k));return 1u;});}return true;};
    check(c.rebuild(id,n,noStop,enumerate),"shuffled million build");c.reset();check(c.open(id,noStop),"shuffled million reopen");
    std::mt19937_64 rng(392);for(int i=0;i<200;++i){StrokeId lo=1+rng()%(n-64);std::array<Group,64> expected{},actual{};for(StrokeId j=0;j<64;++j)expected[j]=row(lo+j);std::sort(expected.begin(),expected.end(),[&](auto a,auto b){return ((a.id-1)*inv)%n<((b.id-1)*inv)%n;});size_t count=0;check(c.query(id,{double(lo*4),0,double((lo+63)*4+2),2},actual,count,noStop)==GlobalCatalog::Result::Ok&&count==64&&actual==expected,"shuffled order oracle");}
    check(st.dynamicPeak<=8ull<<20&&b.peakFileBytes<=spatial::diskLimit,"shuffled million limits");std::printf("PASS shuffled million 200 ordered windows, 12800 exact groups, peak=%llu scratch=%llu\n",(unsigned long long)b.peakFileBytes,(unsigned long long)st.dynamicPeak.load());
    c.reset();check(st.dynamicBytes==0,"shuffled release");
}
static void denseCapacity(){Temp tmp;SqliteBacking b(tmp.file());spatial::Stats st;GlobalCatalog c(st,b,nullptr,8ull<<20);auto initial=scene(50,false);auto before=initial.identity(),after=before;++after.revision;check(build(c,initial),"dense baseline");size_t generated=0;
    constexpr StrokeId count=1000000;
    auto enumerate=[&](auto emit){for(StrokeId k=1;k<=count;++k){++generated;emit(k,2,[&](auto add){for(auto g:makeRows(k,2,float(k*4)))add(g);return 72u;});}return true;};
    auto started=spatial::Clock::now();bool built=c.rebuild(after,count,noStop,enumerate);
    std::printf("dense build=%d generated=%zu peak=%llu scratch=%llu native=%llu time_ms=%.3f invalid=%llu capacity=%llu io=%llu\n",built,generated,(unsigned long long)b.peakFileBytes,(unsigned long long)st.dynamicPeak.load(),(unsigned long long)st.diskBytes.load(),spatial::elapsed(started)/1e6,(unsigned long long)st.invalid.load(),(unsigned long long)st.capacity.load(),(unsigned long long)st.ioFaults.load());std::fflush(stdout);
    check(built&&generated==count&&c.groups()==2000000,"dense two-group build");c.reset();check(c.open(after,noStop),"dense reopen");
    std::mt19937_64 rng(13792);for(int i=0;i<200;++i){StrokeId k=1+StrokeId(rng()%count);auto rows=makeRows(k,2,float(k*4));std::array<Group,4> out{};size_t n=0;check(c.query(after,{double(k*4)+1,0,double(k*4)+1,104},out,n,noStop)==GlobalCatalog::Result::Ok&&n==2&&out[0]==rows[0]&&out[1]==rows[1],"dense exact query");}
    auto old=makeRows(count/2,2,float(count/2*4)),changed=makeRows(count/2,3,float(count/2*4)+.25f);auto next=after;++next.revision;auto f=[&](auto& e){e.replace(stroke(old),stroke(changed));};auto writes=b.writes;check(c.edit(after,next,count,noStop,f),"dense edit");check(b.writes-writes<64,"dense local edit");c.reset();check(c.open(next,noStop),"dense edited reopen");
    check(st.dynamicPeak<=8ull<<20&&b.peakFileBytes<=spatial::diskLimit,"dense limits");std::printf("PASS dense two-group million 200 exact queries, 2M groups, durable local edit, peak=%llu scratch=%llu\n",(unsigned long long)b.peakFileBytes,(unsigned long long)st.dynamicPeak.load());
}
static void pageCodec(){using namespace spatial;std::mt19937_64 rng(18327);std::array<spatial::Record,compactSpanFanout> rows{};std::array<uint64_t,compactSpanFanout> geometry{};
    auto coord=[&]{return float(double(int64_t(rng()))/1e12);};
    for(size_t i=0;i<rows.size();++i){float x=coord(),y=coord(),z=coord(),w=coord();rows[i]={{std::min(x,z),std::min(y,w),std::max(x,z),std::max(y,w)},StrokeId((rng()&INT64_MAX)|1),((rng()%999900)<<32)|(1+rng()%64)};geometry[i]=(rng()&INT64_MAX)|1;}
    rows[0]={{-0.f,-0.f,+0.f,+0.f},INT64_MAX,(1000000ull<<32)|1};geometry[0]=INT64_MAX;
    auto get=[&](size_t i){return std::pair{rows[i],geometry[i]};};check(!spatial::Page::layout(rows.size(),true,get),"incompressible page admission");
    for(size_t part=0;part<2;++part){spatial::Page p{};auto at=[&](size_t i){return get(part*fixedSpanFanout+i);};p.encodeSpan(fixedSpanFanout,0,at);p.checksum=p.digest();check(p.valid(),"high entropy split page");
        for(size_t i=0;i<fixedSpanFanout;++i){auto [r,g]=at(i);auto decoded=p.record(i);check(decoded.key==r.key&&decoded.value==r.value&&p.geometryAt(i)==g&&!std::memcmp(&decoded.box,&r.box,sizeof(Box)),"exact high entropy bits");}
        auto corrupt=p;uint8_t bad=255;corrupt.packedTransfer(8,&bad,1,true);corrupt.checksum=corrupt.digest();check(!corrupt.valid(),"CRC-valid invalid column width");corrupt=p;uint64_t overflow=UINT64_MAX;corrupt.packedTransfer(4*9,&overflow,8,true);corrupt.checksum=corrupt.digest();check(!corrupt.valid(),"CRC-valid base overflow");}
    // Exercise the actual adaptive STR packer, not only the page codec.
    Temp tmp;SqliteBacking b(tmp.file());spatial::Stats st;GlobalCatalog c(st,b);Scene s;s.rev=INT64_MAX-2;
    for(int i=0;i<2400;++i){StrokeId id=StrokeId((rng()&INT64_MAX)|1);check(!s.rows.contains(id),"fixture id unique");float x=coord(),y=coord();auto g=makeRows(id,s.rev,x);g[0].box={x,y,x+1,y+1};g[1].box={x,y+2,x+1,y+3};s.order.push_back(id);s.rows[id]=g;}
    check(build(c,s),"high entropy catalog build");c.reset();check(c.open(s.identity(),noStop),"high entropy reopen");compare(c,s,{-1e8,-1e8,1e8,1e8});auto before=s.identity();auto id=s.order[1200];auto old=s.rows[id];++s.rev;auto next=old;for(auto& g:next){g.geometry=s.rev;g.box.minX-=5;g.box.maxX+=5;}s.rows[id]=next;auto edit=[&](auto& e){e.replace(stroke(old),stroke(next));};check(c.edit(before,s.identity(),s.order.back(),noStop,edit),"high entropy replacement");c.reset();check(c.open(s.identity(),noStop),"high entropy edited reopen");compare(c,s,{-1e8,-1e8,1e8,1e8});std::puts("PASS compressed pages exact bits (896 high entropy rows), adaptive packing, 2400 high-ID strokes, CRC-valid width/base corruption, durable edit");}
static void proofFaults(){Temp tmp;SqliteBacking b(tmp.file());spatial::Stats st;GlobalCatalog c(st,b);auto s=scene(100,true);auto id=s.identity();CatalogProof proof;for(auto k:s.order){for(auto g:s.rows.at(k))proof.group(g);proof.stroke(k,72);}
    for(int mode=0;mode<2;++mode){check(build(c,s),"proof baseline");c.reset();check(c.open(id,noStop,&proof),"canonical proof baseline");c.reset();auto m=b.load();check(bool(m),"proof manifest");auto page=mode?m->sequenceRoot:m->spatialRoot;spatial::Page p{};b.get(page,p);
        if(mode){auto a=p.record(0),z=p.record(1);p.setPacked(0,z);p.setPacked(1,a);}else{auto r=p.record(0);r.box.minX-=10;p.setPacked(0,r,p.geometryAt(0));}
        p.checksum=p.digest();check(p.valid(),"structurally valid mutation");b.begin(false);b.put(page,p);b.commit(*m);check(c.open(id,noStop),"structural-only audit fixture");c.reset();check(!c.open(id,noStop,&proof),"canonical proof mismatch");}
    check(build(c,s)&&c.open(id,noStop,&proof),"proof recovery");std::puts("PASS source-derived proof rejects CRC-valid bounds mutation and paint-order swap, rebuild restores");}
// Independent linked-order oracle, including split strokes and cancellation.
static void orderedPages(size_t n){
    Temp tmp;SqliteBacking b(tmp.file());spatial::Stats st;GlobalCatalog c(st,b,nullptr,8ull<<20);
    auto s=scene(n,true);check(build(c,s),"ordered build");auto id=s.identity();
    const Window full{-1,-1,double(n*4+4),105};
    for(bool reverse:{false,true})for(size_t credit:{size_t(8192),size_t(127)}){
        if(n>10000&&credit==127)continue;
        auto cursor=c.beginOrdered(id,full,reverse);check(bool(cursor),"ordered begin");
        auto rows=c.queryRows(credit);size_t at=0,pages=0,count=0;
        auto t=spatial::Clock::now();
        while(!cursor->done()){
            check(c.nextOrdered(*cursor,rows,count,noStop)==GlobalCatalog::Result::Ok&&count>0&&count<=credit,"ordered page");
            for(size_t i=0;i<count;++i,++at)check(rows[i]==s.rows.at(s.order.at(reverse?n-1-at/2:at/2)).at(at%2),"ordered exact oracle");
            ++pages;
        }
        check(at==2*n,"ordered complete");check(c.nextOrdered(*cursor,rows,count,noStop)==GlobalCatalog::Result::Ok&&count==0,"ordered EOF");
        std::printf("PASS ordered reverse=%d n=%zu groups=%zu credit=%zu pages=%zu ms=%.3f scratch=%llu\n",reverse,n,at,credit,pages,spatial::elapsed(t)/1e6,(unsigned long long)st.dynamicPeak.load());
    }
    auto cursor=c.beginOrdered(id,full);check(bool(cursor),"cancel begin");std::array<Group,7> out{};out.fill(Group{{1,2,3,4},123,1,0,1});auto untouched=out;size_t count=123;unsigned calls=0;
    auto cancel=[&]{return ++calls>=50;};check(c.nextOrdered(*cursor,out,count,cancel)==GlobalCatalog::Result::Cancelled&&count==0&&out==untouched&&!cursor->done(),"cancel no prefix");
    check(c.nextOrdered(*cursor,out,count,noStop)==GlobalCatalog::Result::Ok&&count==7&&out[0]==s.rows.at(s.order[0])[0],"retry same position");
    auto old=s.rows.at(s.order[0]);auto changed=old;++s.rev;for(auto& g:changed)g.geometry=s.rev;s.rows[s.order[0]]=changed;
    auto fn=[&](auto& e){e.replace(stroke(old),stroke(changed));};check(c.edit(id,s.identity(),s.order.back(),noStop,fn),"edit generation");
    check(c.nextOrdered(*cursor,out,count,noStop)==GlobalCatalog::Result::Unavailable&&count==0,"stale cursor rejected");
    auto empty=c.beginOrdered(s.identity(),{-100,-100,-90,-90});check(empty&&c.nextOrdered(*empty,out,count,noStop)==GlobalCatalog::Result::Ok&&count==0&&empty->done(),"empty EOF");
    c.reset();check(st.dynamicBytes==0&&st.dynamicPeak<=8ull<<20,"ordered bounded scratch release");
    std::puts("PASS cancelled range unchanged, retry, stale generation, empty coverage");
}
int main(int argc,char** argv){if(argc>1&&std::string_view(argv[1])=="ordered")orderedPages(argc>2?std::stoul(argv[2]):1000);else if(argc>1&&std::string_view(argv[1])=="faults")faults();else if(argc>1&&std::string_view(argv[1])=="scale")scale();else if(argc>1&&std::string_view(argv[1])=="million")millionCapacity();else if(argc>1&&std::string_view(argv[1])=="semantic")semanticFaults();else if(argc>1&&std::string_view(argv[1])=="shuffled")shuffledMillion();else if(argc>1&&std::string_view(argv[1])=="dense")denseCapacity();else if(argc>1&&std::string_view(argv[1])=="codec")pageCodec();else if(argc>1&&std::string_view(argv[1])=="proof")proofFaults();else randomTests(argc>1?std::atoi(argv[1]):16);}
