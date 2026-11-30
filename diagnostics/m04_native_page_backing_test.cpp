#include "tablet/native_page_backing.hpp"
#include "tablet/global_span_catalog.hpp"
#include <filesystem>
#include <sys/wait.h>
#include <random>
#include <cstdio>
using namespace engine::tablet;
using namespace engine::tablet::spatial;
using engine::tablet::spans::Group;using engine::tablet::spans::GlobalCatalog;
using Point=NativePageBacking::Point;
static auto noStop=[](){return false;};
static void check(bool b,const char* why){if(!b){std::fprintf(stderr,"FAIL %s\n",why);std::abort();}}
struct Temp{char path[64]="/tmp/ip-native-pages-XXXXXX";Temp(){check(mkdtemp(path),"temp");}~Temp(){std::filesystem::remove_all(path);}std::string file(const char* name)const{return std::string(path)+"/"+name;}};
static GenerationIdentity identity(uint64_t rev){GenerationIdentity id{};id.document[0]=29;id.revision=int64_t(rev);id.source[0]=uint8_t(rev);return id;}
static Group group(Key id,int64_t rev=1,float y=0){float x=float(id*4);return {{x,y,x+2,y+2},id,rev,0,1};}
static bool build(GlobalCatalog& c,GenerationIdentity id,size_t n){auto enumerate=[&](auto emit){for(Key k=1;k<=Key(n);++k)emit(k,id.revision,[&](auto add){add(group(k,id.revision));return 1u;});return true;};return c.rebuild(id,n,noStop,enumerate);}
static bool replace(GlobalCatalog& c,Key id,Key tail){auto a=group(id),b=group(id,2,10);auto edit=[&](auto& e){e.replace({id,1,1,std::span(&a,1)},{id,2,1,std::span(&b,1)});};return c.edit(identity(1),identity(2),tail,noStop,edit);}
static void query(GlobalCatalog& c,GenerationIdentity id,Key key,Group expected){std::array<Group,4> out{};size_t n=0;auto b=expected.box;check(c.query(id,{b.minX,b.minY,b.maxX,b.maxY},out,n,noStop)==GlobalCatalog::Result::Ok&&n==1&&out[0]==expected&&out[0].id==key,"exact query");}
struct Fault {Point target=Point::PageWritten;int remaining=0;bool crash=false;};
static void hook(Point p,void* data){auto& f=*static_cast<Fault*>(data);if(p==f.target&&f.remaining>0&&--f.remaining==0){if(f.crash)_exit(0);throw Failure::Io;}}
static void wait(pid_t p){int s=0;check(p>0&&waitpid(p,&s,0)==p&&WIFEXITED(s)&&WEXITSTATUS(s)==0,"child at fault point");}
static void baseline(Temp& t,size_t n=1400){NativePageBacking b(t.path);Stats s;GlobalCatalog c(s,b);check(build(c,identity(1),n),"baseline build");}
static void assertOld(Temp& t,size_t n=1400){NativePageBacking b(t.path);Stats s;GlobalCatalog c(s,b);check(c.open(identity(1),noStop)&&c.groups()==n,"old generation");query(c,identity(1),3,group(3));}
static void faults(){constexpr size_t n=1400;int count=0;
    for(auto point:{Point::JournalReady,Point::RecordReady,Point::PageWritten,Point::ManifestWritten,Point::MainSynced}){
        Temp t;Fault f{point,0,false};NativePageBacking b(t.path,diskLimit,hook,&f);Stats s;GlobalCatalog c(s,b);check(build(c,identity(1),n),"fault baseline");f.remaining=1;
        check(!replace(c,3,n)&&!c.ready()&&f.remaining==0,"injected failure");check(c.open(identity(1),noStop),"fault rollback reopen");query(c,identity(1),3,group(3));++count;
        check(b.peakReserved<=diskLimit&&b.peakAllocated<=diskLimit,"fault quota");
    }
    for(auto point:{Point::JournalReady,Point::RecordReady,Point::PageWritten,Point::ManifestWritten,Point::MainSynced,Point::JournalRemoved}){
        Temp t;baseline(t,n);auto p=fork();check(p>=0,"fork");if(!p){try{Fault f{point,1,true};NativePageBacking b(t.path,diskLimit,hook,&f);Stats s;GlobalCatalog c(s,b);if(!c.open(identity(1),noStop))_exit(2);replace(c,3,n);_exit(3);}catch(...){_exit(4);}}wait(p);
        NativePageBacking b(t.path);Stats s;GlobalCatalog c(s,b);const bool committed=point==Point::JournalRemoved;
        check(c.open(identity(committed?2:1),noStop),"death recovery");query(c,identity(committed?2:1),3,committed?group(3,2,10):group(3));++count;
    }
    // Repeated death during rollback must be idempotent.
    {Temp t;baseline(t,n);auto p=fork();check(p>=0,"fork edit");if(!p){Fault f{Point::PageWritten,1,true};NativePageBacking b(t.path,diskLimit,hook,&f);Stats s;GlobalCatalog c(s,b);if(!c.open(identity(1),noStop))_exit(2);replace(c,3,n);_exit(3);}wait(p);
        for(int i=0;i<3;++i){auto r=fork();check(r>=0,"fork rollback");if(!r){Fault f{Point::RollbackPage,1,true};NativePageBacking b(t.path,diskLimit,hook,&f);_exit(3);}wait(r);}assertOld(t,n);count+=3;}
    // An incomplete UNADMITTED append is harmless; truncating an admitted
    // record or corrupting the sealed durable counter must fail closed.
    for(int variant=0;variant<4;++variant){Temp t;baseline(t,n);auto p=fork();check(p>=0,"fork corruption");if(!p){Fault f{variant==0?Point::JournalReady:Point::PageWritten,1,true};NativePageBacking b(t.path,diskLimit,hook,&f);Stats s;GlobalCatalog c(s,b);if(!c.open(identity(1),noStop))_exit(2);replace(c,3,n);_exit(3);}wait(p);
        auto path=t.file("pages.rollback");int fd=open(path.c_str(),O_RDWR);check(fd>=0,"journal exists");auto end=lseek(fd,0,SEEK_END);check(end>0,"journal size");uint8_t byte=0;
        if(variant==0){std::array<uint8_t,17> partial{};check(pwrite(fd,partial.data(),partial.size(),end)==ssize_t(partial.size()),"partial append");}
        else if(variant==1)check(ftruncate(fd,end-(pageBytes+40))==0,"drop admitted record");
        else {off_t pos=variant==2?off_t(pageBytes+64):end-1;check(pread(fd,&byte,1,pos)==1,"read corruption");byte^=1;check(pwrite(fd,&byte,1,pos)==1,"write corruption");}check(fsync(fd)==0,"sync corruption");close(fd);
        if(variant==0)assertOld(t,n);else{bool rejected=false;try{NativePageBacking b(t.path);}catch(Failure f){rejected=f==Failure::Invalid;}check(rejected&&std::filesystem::exists(path),"corrupt journal fail closed");}++count;}
    {Temp t;NativePageBacking owner(t.path);bool rejected=false;try{NativePageBacking concurrent(t.path);}catch(Failure){rejected=true;}check(rejected,"exclusive owner");}
    std::printf("PASS native failure/death/recovery/corruption cases=%d exclusive owner\n",count);
}
static void quota(){Temp t;constexpr uint64_t cap=16*pageBytes;NativePageBacking b(t.path,cap);Stats s;GlobalCatalog c(s,b,nullptr,ramLimit,cap);check(build(c,identity(1),1000),"quota baseline");auto prior=b.writes;
    check(!build(c,identity(2),1800)&&!c.ready()&&s.capacity>0&&b.writes>prior,"quota rejection during replace");check(c.open(identity(1),noStop),"quota rollback");query(c,identity(1),3,group(3));check(b.peakReserved<=cap&&b.peakAllocated<=cap,"quota bounded");
    check(build(c,identity(3),1),"shrink");c.reset();check(c.open(identity(3),noStop)&&c.groups()==1,"shrink reopen");auto state=b.load();check(state&&std::filesystem::file_size(t.file("pages.bin"))==(state->pages+1)*pageBytes,"trim exact");
    std::printf("PASS native quota rejection, old generation intact, shrink peak_reserved=%llu peak_allocated=%llu cap=%llu\n",(unsigned long long)b.peakReserved,(unsigned long long)b.peakAllocated,(unsigned long long)cap);
}
static void replacement(){
    Temp t;constexpr uint64_t cap=16*pageBytes;
    {NativePageBacking b(t.path,cap);Stats s;GlobalCatalog c(s,b,nullptr,ramLimit,cap);
        check(build(c,identity(1),1000),"replacement baseline");
        auto refusals=b.quotaRefusals;check(!build(c,identity(2),1800)&&b.quotaRefusals>refusals,"overlap quota refusal");
        check(c.open(identity(1),noStop),"old still intact before explicit discard");c.reset();
        check(b.discardDerived()&&!b.load()&&!b.discardDerived(),"exclusive derived reset");
        check(build(c,identity(2),1800),"replacement fits without old journal overlap");
        c.reset();check(c.open(identity(2),noStop)&&c.groups()==1800,"replacement reopened");query(c,identity(2),17,group(17,2));
        check(b.peakReserved<=cap&&b.peakAllocated<=cap&&b.discards==1,"replacement quota");}
    // Process death after discarding the derived image leaves an empty valid
    // backing. No old canonical payload was stored in this directory.
    auto p=fork();check(p>=0,"fork discard");if(!p){NativePageBacking b(t.path,cap);if(!b.discardDerived())_exit(2);_exit(0);}wait(p);
    {NativePageBacking b(t.path,cap);check(!b.load(),"death after discard leaves no published image");Stats s;GlobalCatalog c(s,b,nullptr,ramLimit,cap);check(build(c,identity(3),1000),"rebuild after discard death");}
    std::printf("PASS derived replacement after quota rollback and death after discard; cap=%llu\n",(unsigned long long)cap);
}
static void scale(){Temp t;NativePageBacking b(t.path);Stats s;GlobalCatalog c(s,b,nullptr,8ull<<20);constexpr size_t n=1000000;auto start=Clock::now();check(build(c,identity(1),n),"native 1M build");auto buildNs=elapsed(start);c.reset();start=Clock::now();check(c.open(identity(1),noStop),"native 1M reopen");auto openNs=elapsed(start);
    std::mt19937_64 r(42);for(int i=0;i<500;++i){auto k=Key(1+r()%n);query(c,identity(1),k,group(k));}auto prior=b.writes,undo=b.undoPages;check(replace(c,3,n),"native 1M edit");auto writes=b.writes-prior;check(writes<64&&b.undoPages-undo<64,"native local edit");c.reset();check(c.open(identity(2),noStop),"native edited reopen");query(c,identity(2),3,group(3,2,10));
    check(b.peakReserved<=diskLimit&&b.peakAllocated<=diskLimit&&s.dynamicPeak<=8ull<<20,"native 1M cap");std::printf("PASS native sparse 1M groups=%llu build_ms=%.3f reopen_ms=%.3f edit_pages=%llu undo_pages=%llu peak_reserved=%llu peak_allocated=%llu scratch=%llu exact_queries=501\n",(unsigned long long)c.groups(),buildNs/1e6,openNs/1e6,(unsigned long long)writes,(unsigned long long)(b.undoPages-undo),(unsigned long long)b.peakReserved,(unsigned long long)b.peakAllocated,(unsigned long long)s.dynamicPeak.load());
}
static void dense(){Temp t;NativePageBacking b(t.path);Stats s;GlobalCatalog c(s,b,nullptr,8ull<<20);constexpr Key n=1000000;
    auto rows=[](Key k,int64_t rev,float dx=0){float x=float(k*4)+dx;return std::array<Group,2>{{{{x,0,x+2,2},k,rev,0,64},{{x,100,x+3,104},k,rev,64,8}}};};
    auto enumerate=[&](auto emit){for(Key k=1;k<=n;++k)emit(k,1,[&](auto add){for(auto g:rows(k,1))add(g);return 72u;});return true;};
    check(c.rebuild(identity(1),n,noStop,enumerate)&&c.groups()==2*n,"native dense build");c.reset();check(c.open(identity(1),noStop),"native dense reopen");
    std::mt19937_64 rng(8721);for(int i=0;i<200;++i){Key k=1+Key(rng()%n);auto expected=rows(k,1);std::array<Group,4> actual{};size_t count=0;check(c.query(identity(1),{double(k*4)+1,0,double(k*4)+1,104},actual,count,noStop)==GlobalCatalog::Result::Ok&&count==2&&actual[0]==expected[0]&&actual[1]==expected[1],"native dense exact query");}
    auto old=rows(n/2,1),next=rows(n/2,2,.25f);auto edit=[&](auto& e){e.replace({n/2,1,72,old},{n/2,2,72,next});};auto prior=b.writes;check(c.edit(identity(1),identity(2),n,noStop,edit)&&b.writes-prior<64,"native dense local edit");c.reset();check(c.open(identity(2),noStop),"native dense edited reopen");query(c,identity(2),n/2,next[0]);
    check(b.peakReserved<=diskLimit&&b.peakAllocated<=diskLimit&&s.dynamicPeak<=8ull<<20,"native dense cap");std::printf("PASS native dense 1M strokes, 2M groups, 201 exact queries, local edit, peak_reserved=%llu peak_allocated=%llu scratch=%llu\n",(unsigned long long)b.peakReserved,(unsigned long long)b.peakAllocated,(unsigned long long)s.dynamicPeak.load());
}
// Larger production backing: actual allocated pages, not a sparse file or
// manifest-only test. Multi-span groups simulate index density, not raw ink.
static void aboveLegacyQuota(){
    Temp t;constexpr Key n=2000000;
    auto groups=[](Key k,int64_t rev,float dy=0){float x=float(k*4);return std::array<Group,2>{{{{x,dy,x+2,dy+2},k,rev,0,64},{{x,100+dy,x+3,104+dy},k,rev,64,16}}};};
    auto enumerate=[&](auto emit){for(Key k=1;k<=n;++k)emit(k,1,[&](auto add){for(auto g:groups(k,1))add(g);return 80u;});return true;};
    check(NativePageBacking::availableBudget(0,0,256ull<<20)==0,"free reserve");
    check(NativePageBacking::availableBudget(10*pageBytes,4*pageBytes,(256ull<<20)+16*pageBytes)==30*pageBytes,"available quota includes owned files");
    check(NativePageBacking::availableBudget(0,0,UINT64_MAX)==maxIndexBytes,"bitmap address envelope");
    uint64_t initialBytes=0,scratch=0;double buildMs=0,reopenMs=0;
    {NativePageBacking b(t.path,0);check(b.limit()>diskLimit,"adaptive quota above legacy limit");Stats stats;GlobalCatalog catalog(stats,b,nullptr,ramLimit,b.limit());
        auto start=Clock::now();check(catalog.rebuild(identity(1),n,noStop,enumerate),"2M strokes 4M group index build");buildMs=elapsed(start)/1e6;
        check(catalog.groups()==4'000'000&&stats.diskBytes>diskLimit,"actual pages exceed old limit");initialBytes=stats.diskBytes;catalog.reset();auto state=b.load();check(state&&state->pages>4096&&generation_wire::decode(generation_wire::encode(*state)).pages==state->pages,"large manifest round trip");
        // Journal actual old page above the legacy maximum, then roll it back.
        Page before{},changed{};const uint64_t page=state->pages;b.get(page,before);changed=before;changed.checksum^=1;b.begin(false);b.put(page,changed);b.abort();Page restored{};b.get(page,restored);check(std::memcmp(&before,&restored,sizeof(Page))==0,"high page rollback exact");
        start=Clock::now();check(catalog.open(identity(1),noStop),"large reopen");reopenMs=elapsed(start)/1e6;
        std::mt19937_64 rng(42);for(int i=0;i<250;++i){auto k=Key(1+rng()%n);auto g=groups(k,1);std::array<Group,4> actual{};size_t count=0;
            check(catalog.query(identity(1),{double(k*4)+1,0,double(k*4)+1,104},actual,count,noStop)==GlobalCatalog::Result::Ok&&count==2&&actual[0]==g[0]&&actual[1]==g[1],"large sparse exact query");}
        auto old=groups(n-1,1),updated=groups(n-1,2,10);auto edit=[&](auto& e){e.replace({n-1,1,80,old},{n-1,2,80,updated});};check(catalog.edit(identity(1),identity(2),n,noStop,edit),"large local edit");scratch=stats.dynamicPeak;}
    {NativePageBacking b(t.path,0);Stats stats;GlobalCatalog catalog(stats,b,nullptr,ramLimit,b.limit());check(catalog.open(identity(2),noStop),"large persisted edit reopen");query(catalog,identity(2),n-1,groups(n-1,2,10)[0]);check(stats.dynamicPeak<=ramLimit,"large scratch bounded");scratch=std::max(scratch,stats.dynamicPeak.load());}
    std::printf("PASS adaptive native 2M strokes 4M synthetic spatial groups logical_bytes=%llu scratch=%llu build_ms=%.3f reopen_ms=%.3f; 251 queries, high-page rollback, persisted edit\n",(unsigned long long)initialBytes,(unsigned long long)scratch,buildMs,reopenMs);
}
int main(int argc,char** argv){try{if(argc>1&&std::string_view(argv[1])=="above-legacy")aboveLegacyQuota();else if(argc>1&&std::string_view(argv[1])=="scale")scale();else if(argc>1&&std::string_view(argv[1])=="dense")dense();else{faults();quota();replacement();}}catch(Failure f){std::fprintf(stderr,"FAIL unexpected failure %d\n",int(f));return 1;}}
