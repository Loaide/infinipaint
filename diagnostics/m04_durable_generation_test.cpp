#include "m04_sqlite_page_backing.hpp"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <numeric>
#include <map>
#include <sys/wait.h>
using namespace engine::tablet::spatial;
using engine::tablet::spatial::host::SqliteBacking;
static auto noStop=[](){return false;};
static void check(bool b,const char* why){if(!b){std::fprintf(stderr,"FAIL %s\n",why);std::abort();}}
struct Temp {char path[64]="/tmp/ip-generation-XXXXXX";Temp(){check(mkdtemp(path)!=nullptr,"temp");}~Temp(){std::filesystem::remove_all(path);}std::string file()const{return std::string(path)+"/pages.sqlite";}};
struct Scene {std::vector<Key> order;std::map<Key,Box> boxes;int64_t rev=1;
    GenerationIdentity identity()const {GenerationIdentity i{};i.document[0]=19;i.revision=rev;engine::document::SourceDigest hash;
        for(auto k:order){hash.update(std::span(reinterpret_cast<const uint8_t*>(&k),sizeof(k)));const auto b=boxes.at(k);hash.update(std::span(reinterpret_cast<const uint8_t*>(&b),sizeof(b)));}i.source=hash.finish();return i;}
};
static Scene scene(size_t n,bool shuffle=false){Scene s;for(size_t i=0;i<n;++i){Key k=Key(i+1);float x=float(i*4);s.order.push_back(k);s.boxes[k]={x,0,x+2,2};}if(shuffle){std::mt19937_64 rng(13792);std::shuffle(s.order.begin(),s.order.end(),rng);}return s;}
static bool build(Index& index,const Scene& s){return index.rebuild("",s.order.size(),[&](auto emit){for(auto id:s.order)emit(id,s.boxes.at(id));return true;},noStop);}
static uint64_t queries=0;
static void compare(Index& index,const Scene& s,Window win){std::vector<Key> expected;for(auto k:s.order)if(win.hits(s.boxes.at(k)))expected.push_back(k);std::vector<Key> result(expected.size()+1);size_t count=0;check(index.query(win,result,count,noStop)==Index::Result::Ok&&count==expected.size()&&std::equal(expected.begin(),expected.end(),result.begin()),"query oracle");++queries;}
static void edit(Index& index,Scene& s,std::mt19937_64& rng,Key& next){auto k=s.order[rng()%s.order.size()];auto old=s.boxes.at(k);auto op=rng()%3;check(index.reserveOverlay(1,1,noStop),"overlay");index.beginUpdate();
    if(op==0&&s.order.size()>10){index.remove(k,old);s.boxes.erase(k);s.order.erase(std::find(s.order.begin(),s.order.end(),k));}
    else if(op==1){Key id=next++;Box b{old.minX,4,old.maxX,7};index.insertAfter(k,id,b);s.order.insert(std::find(s.order.begin(),s.order.end(),k)+1,id);s.boxes[id]=b;}
    else{Box b{old.minX,old.minY+1,old.maxX,old.maxY+1};index.replace(k,b,old);s.boxes[k]=b;}
    index.finishUpdate(s.order.back());++s.rev;
}
static void randomTests(int seeds){for(int seed=1;seed<=seeds;++seed){Temp temp;SqliteBacking backing(temp.file());Stats stats;auto index=std::make_unique<Index>(stats,nullptr,ramLimit,diskLimit,&backing);auto s=scene(777,true);check(build(*index,s)&&index->publishDurable(s.identity(),noStop),"initial commit");std::mt19937_64 rng(seed);Key next=778;
    for(int batch=0;batch<30;++batch){for(int i=0;i<9;++i)edit(*index,s,rng,next);check(index->publishDurable(s.identity(),noStop),"edit commit");if(batch%3==0){index->reset();check(index->openDurable(s.identity(),noStop),"reopen paired root");}double x=double(rng()%3100);compare(*index,s,{x,-1,x+257,100});if(batch%5==0)compare(*index,s,{-1e6,-1e6,1e6,1e6});}
    check(backing.peakFileBytes<=diskLimit&&stats.diskPeak<=diskLimit,"observed quota");index->reset();check(stats.dynamicBytes==0,"release");}
    std::printf("PASS seeds=%d edits=%d ordered_queries=%llu durable reopens=%d\n",seeds,seeds*270,(unsigned long long)queries,seeds*10);
}
static void faults(){Temp temp;auto baseline=scene(700,true);auto identity=baseline.identity();Stats stats;SqliteBacking backing(temp.file());auto index=std::make_unique<Index>(stats,nullptr,ramLimit,diskLimit,&backing);check(build(*index,baseline)&&index->publishDurable(identity,noStop),"baseline");index->reset();
    for(int i=0;i<4;++i){auto other=identity;switch(i){case 0:other.document[1]=1;break;case 1:++other.revision;break;case 2:other.source[0]^=1;break;case 3:++other.recipe;break;}check(!index->openDurable(other,noStop)&&!index->ready(),"wrong identity");}
    for(int n=0;n<12;++n){check(index->openDurable(identity,noStop),"reopen before failure");auto s=baseline;std::mt19937_64 rng(2);Key next=701;for(int i=0;i<20;++i)edit(*index,s,rng,next);backing.failAfter=n;backing.failCommit=true;check(!index->publishDurable(s.identity(),noStop)&&!index->ready(),"rollback failure");backing.failAfter=-1;backing.failCommit=false;check(index->openDurable(identity,noStop),"old generation intact");compare(*index,baseline,{-1e6,-1e6,1e6,1e6});index->reset();}
    for(int n=1;n<=20;++n){check(index->openDurable(identity,noStop),"reopen before cancel");auto s=baseline;std::mt19937_64 rng(3);Key next=701;for(int i=0;i<12;++i)edit(*index,s,rng,next);int polls=0;auto cancel=[&]{return ++polls>=n;};check(!index->publishDurable(s.identity(),cancel)&&!index->ready(),"cancel no publish");check(index->openDurable(identity,noStop),"old durable after cancel");index->reset();}
    check(index->openDurable(identity,noStop),"same rev test");auto s=baseline;std::mt19937_64 rng(5);Key next=701;edit(*index,s,rng,next);check(!index->publishDurable(identity,noStop),"dirty same revision rejected");check(index->openDurable(identity,noStop),"same revision rollback");index->reset();
    // Simulate process death with an uncommitted SQLite transaction; no
    // normal destructor/rollback runs in the child. SQLite recovery owns it.
    backing.close();pid_t child=fork();check(child>=0,"fork");if(!child){try{SqliteBacking b(temp.file());Stats st;Index i(st,nullptr,ramLimit,diskLimit,&b);if(!i.openDurable(identity,noStop))_exit(2);auto sc=baseline;Key id=701;std::mt19937_64 random(6);for(int j=0;j<100;++j)edit(i,sc,random,id);_exit(0);}catch(...){_exit(3);}}
    int status=0;check(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0,"crash simulation");SqliteBacking recovered(temp.file());Stats st;Index loaded(st,nullptr,ramLimit,diskLimit,&recovered);check(loaded.openDurable(identity,noStop),"crash recovered");compare(loaded,baseline,{-1e6,-1e6,1e6,1e6});loaded.reset();
    auto state=recovered.load();check(bool(state),"manifest");recovered.corruptPage(state->spatialRoot,true);check(!loaded.openDurable(identity,noStop),"valid CRC bad bound rejected");check(build(loaded,baseline)&&loaded.publishDurable(identity,noStop),"recover bound corruption");loaded.reset();state=recovered.load();recovered.corruptPage(state->sequenceRoot,false);check(!loaded.openDurable(identity,noStop),"corrupt order rejected");check(build(loaded,baseline)&&loaded.publishDurable(identity,noStop),"recover crc corruption");loaded.reset();state=recovered.load();recovered.removePage(state->locatorRoot);check(!loaded.openDurable(identity,noStop),"missing page rejected");
    std::puts("PASS 4 identity mismatches, 12 write/commit faults, 20 cancellation positions, stale same revision, process death rollback, CRC and semantic bound corruption, missing page");
}
static void scale(){for(size_t n:{1000,10000,100000}){Temp temp;SqliteBacking backing(temp.file());Stats stats;Index index(stats,nullptr,ramLimit,diskLimit,&backing);auto s=scene(n);auto identity=s.identity();auto start=Clock::now();check(build(index,s)&&index.publishDurable(identity,noStop),"scale build");auto buildNs=elapsed(start);index.reset();start=Clock::now();check(index.openDurable(identity,noStop),"scale reopen");auto reopen=elapsed(start);auto before=backing.writes;index.beginUpdate();for(size_t i=0;i<256&&i<n;++i){Key k=Key(i+1);auto b=s.boxes.at(k);auto newBox=b;newBox.minY+=1;newBox.maxY+=1;index.replace(k,newBox,b);s.boxes[k]=newBox;}index.finishUpdate(s.order.back());++s.rev;start=Clock::now();check(index.publishDurable(s.identity(),noStop),"scale local publish");auto editNs=elapsed(start);auto writes=backing.writes-before;check(writes<64,"bounded touched writes");compare(index,s,{0,0,1024,4});index.reset();check(index.openDurable(s.identity(),noStop),"scale reopen edit");compare(index,s,{0,0,1024,4});std::printf("N=%zu logical_bytes=%llu sqlite_bytes=%llu observed_peak_files=%llu build_ms=%.3f audit_reopen_ms=%.3f local_commit_ms=%.3f local_page_writes=%llu\n",n,(unsigned long long)stats.diskBytes.load(),(unsigned long long)backing.fileBytes(),(unsigned long long)backing.peakFileBytes,buildNs/1e6,reopen/1e6,editNs/1e6,(unsigned long long)writes);}}
int main(int argc,char** argv){try{if(argc>1&&std::string_view(argv[1])=="faults")faults();else if(argc>1&&std::string_view(argv[1])=="scale")scale();else randomTests(argc>1?std::atoi(argv[1]):16);}catch(Failure f){std::fprintf(stderr,"unexpected failure %d\n",int(f));return 1;}}
