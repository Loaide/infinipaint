#include "tablet/viewport_exchange.hpp"
#include <cassert>
#include <cstdio>
#include <thread>
#include <barrier>
#include <random>
using namespace engine::tablet::spans;
static ViewportStamp stamp(uint64_t camera=1,uint64_t context=1){return {1,2,3,camera,context,7,0,0,1,128,64};}
static auto wire(uint32_t version=2){std::array<uint8_t,batchHeader> b{};Writer w{b.data()};w.put(batchMagic);w.put(version);w.put(uint32_t(0));w.put(uint32_t(0));w.put(int64_t(7));return b;}
static void coverageOracle(){
    auto source=stamp();auto queried=source.window();auto target=source;
    assert(coversViewport(source,queried,target));++target.camera;
    assert(coversViewport(source,queried,target));
    target.zoom=2;target.x=64;target.y=32;assert(coversViewport(source,queried,target));
    target.x=std::nextafter(64.f,INFINITY);assert(!coversViewport(source,queried,target));
    target=source;target.x=-std::numeric_limits<float>::denorm_min();assert(!coversViewport(source,queried,target));
    target=source;target.zoom=.5;assert(!coversViewport(source,queried,target));
    target=source;target.width++;assert(!coversViewport(source,queried,target));
    target=source;target.width/=2;assert(coversViewport(source,queried,target));
    for(int i=0;i<5;++i){target=source;switch(i){case 0:++target.docHi;break;case 1:++target.docLo;break;case 2:++target.revision;break;case 3:++target.scene;break;case 4:++target.context;break;}assert(!coversViewport(source,queried,target));}
    target=source;target.x=1e30;assert(!target.valid()&&!coversViewport(source,queried,target));
    target=source;target.x=std::numeric_limits<double>::max();assert(!target.valid());
    target=source;target.width=(1<<24)+1;assert(!target.valid());
    auto wrong=queried;wrong.minX+=1;assert(!coversViewport(source,wrong,source));
    auto padded=prefetchWindow(queried);assert(authorizedWindow(padded,queried));
    target=source;target.x+=double(source.width)/source.zoom*.25;
    assert(!coversViewport(source,queried,target)&&coversViewport(source,padded,target));
    target.x=std::nextafter(float(target.x),INFINITY);assert(!coversViewport(source,padded,target));
    auto forged=padded;forged.maxX+=1;assert(!coversViewport(source,forged,source));

    // Randomize supported quantized camera, sizes, zoom, offsets and edges.
    // Independent long double reference containment in the shader mapping.
    std::mt19937_64 gen(13792);unsigned inside=0,outside=0;
    for(int i=0;i<50000;++i){
        source=stamp();source.x=(int(gen()%2000001)-1000000)/16.;source.y=(int(gen()%2000001)-1000000)/16.;
        source.zoom=(1+gen()%160)/10.;source.width=64+int(gen()%2048);source.height=64+int(gen()%2048);
        target=source;target.camera=2;target.zoom=(1+gen()%160)/10.;
        if(i%3==0){target.zoom=source.zoom;target.width/=2;target.height/=2;}
        target.x+=int(gen()%201)-100;target.y+=int(gen()%201)-100;
        const auto edge=[](double p,int size,double z){return (long double)(float)p+size/(long double)(float)z;};
        const bool expected=float(target.x)>=float(source.x)&&float(target.y)>=float(source.y)&&
          edge(target.x,target.width,target.zoom)<=edge(source.x,source.width,source.zoom)&&
          edge(target.y,target.height,target.zoom)<=edge(source.y,source.height,source.zoom);
        assert(coversViewport(source,source.window(),target)==expected);if(expected)++inside;else ++outside;
    }
    assert(inside>100&&outside>100);std::printf("PASS viewport coverage: 50000 independent containment cases (%u inside / %u outside), boundary, identity, zoom, resize and collapsed window rejection\n",inside,outside);
}
static void allocationOracle(){
    assert(viewportAllocated.load()==0);
    {
        ViewportVector<uint8_t> a(viewportAllocationLimit/2),b(viewportAllocationLimit/2);
        assert(viewportAllocated.load()==viewportAllocationLimit);
        bool refused=false;try{ViewportVector<uint8_t> extra(1);}catch(const std::bad_alloc&){refused=true;}
        assert(refused&&viewportAllocated.load()==viewportAllocationLimit);
        a.clear();assert(viewportAllocated.load()==viewportAllocationLimit); // capacity is still allocated
        ViewportVector<uint8_t>{}.swap(a);assert(viewportAllocated.load()==viewportAllocationLimit/2);
        auto c=std::move(b);assert(viewportAllocated.load()==viewportAllocationLimit/2);
    }
    assert(viewportAllocated.load()==0&&viewportAllocationHigh.load()==viewportAllocationLimit);
    // Concurrent reservations cannot both admit when their sum exceeds the limit.
    for(int i=0;i<64;++i){std::barrier sync(2);std::atomic<unsigned> accepted{0};
        auto worker=[&]{ViewportVector<uint8_t> a;sync.arrive_and_wait();try{a.resize(viewportAllocationLimit*3/4);++accepted;}catch(const std::bad_alloc&){}sync.arrive_and_wait();};
        std::thread a(worker),b(worker);a.join();b.join();assert(accepted==1&&viewportAllocated.load()==0);
    }
    std::puts("PASS viewport allocator: exact capacity, refusal, retained capacity, move/swap, 64 concurrent admission races, zero outstanding bytes");
}
static void paintRunOracle(){
    // Distinct and duplicate brush values, including alpha, remain in original order.
    std::mt19937 gen(0x4e4156);for(unsigned seed=0;seed<64;++seed){
        ViewportVector<CompactPaintRun> runs;const unsigned n=4096+(gen()%10000);
        std::vector<std::array<float,4>> colors;std::vector<uint8_t> slots;colors.reserve(n);slots.reserve(n);
        for(unsigned i=0;i<n;++i){unsigned k=seed%3==0?0:seed%3==1?gen()%33:gen()%1001;
            colors.push_back({float(k%7)/6.f,float(k%11)/10.f,float(k%13)/12.f,float(k%17)/16.f});
            slots.push_back(appendCompactPaint(runs,i,colors.back()));}
        size_t at=0;for(const auto& run:runs){assert(run.first==at&&run.count>0&&run.count<=compactIndexChords&&run.used>0&&run.used<=compactPaletteSlots);
            for(unsigned j=0;j<run.count;++j,++at){assert(slots[at]<run.used&&run.palette[slots[at]]==colors[at]);}}
        assert(at==n);if(seed%3==0)assert(runs.size()==(n+compactIndexChords-1)/compactIndexChords);
    }
    assert(viewportAllocated.load()==0);
    std::puts("PASS immutable ordered paint runs: 64 randomized fixtures, exact palette slots, alpha, contiguous index boundaries, monochrome batches and retirement");
}
int main(){
    allocationOracle();coverageOracle();paintRunOracle();
    using Stage=ViewportExchange::Stage;ViewportExchange x;auto b=wire();auto stop=[](){return false;};
    auto invalid=stamp();invalid.zoom=0;assert(!x.request(invalid).serial);
    auto a=x.request(stamp());assert(a.serial&&x.current(a));auto v1=wire(1);assert(x.stage(a,a.stamp.window(),v1,stop)==Stage::Invalid&&!x.claim());
    auto wrong=a.stamp.window();wrong.maxX-=1;assert(x.stage(a,wrong,b,stop)==Stage::Invalid&&!x.claim());
    assert(x.stage(a,a.stamp.window(),b,stop)==Stage::Ready);auto p=x.claim();assert(p&&p->ticket==a);
    auto next=x.request(stamp(2));assert(x.available(next)==Stage::Busy);
    assert(!x.commit(next,[]()noexcept{}));assert(!x.commit(a,[]()noexcept{}));
    x.retire(p);assert(!p&&x.available(next)==Stage::Ready);
    auto forged=next;forged.stamp.docLo=44;assert(x.stage(forged,forged.stamp.window(),b,stop)==Stage::Obsolete);
    assert(x.stage(next,next.stamp.window(),b,stop)==Stage::Ready);p=x.claim();assert(p);
    unsigned commits=0;assert(x.commit(next,[&]()noexcept{++commits;}));assert(!x.commit(next,[&]()noexcept{++commits;}));x.retire(p);
    assert(x.stage(next,next.stamp.window(),b,stop)==Stage::Obsolete&&commits==1);
    // Cancel while decoder is inside a callback. Every iteration uses a real
    // worker and concurrent request owner; the barrier fixes the race boundary.
    for(unsigned i=0;i<500;++i){auto old=x.request(stamp(i+3));std::barrier sync(2);Stage result=Stage::Invalid;
        std::thread worker([&]{bool first=true;auto wait=[&](){if(first){first=false;sync.arrive_and_wait();sync.arrive_and_wait();}return false;};result=x.stage(old,old.stamp.window(),b,wait);});
        sync.arrive_and_wait();ViewportTicket fresh{};if(i%2==0)fresh=x.request(stamp(i+3,2));else x.cancel();sync.arrive_and_wait();worker.join();
        assert(result==Stage::Obsolete&&!x.claim());if(fresh.serial){assert(x.stage(fresh,fresh.stamp.window(),b,stop)==Stage::Ready);p=x.claim();assert(p&&p->ticket==fresh);x.retire(p);}
    }
    {
        ViewportExchange pre;auto t=pre.request(stamp());auto target=stamp(2);target.x=15;
        assert(!pre.reuse(target));assert(pre.stage(t,prefetchWindow(t.stamp.window()),b,stop)==Stage::Ready);
        assert(!pre.reuse(target));auto claim=pre.claim();assert(claim&&!pre.reuse(target));
        assert(pre.commit(t,[]()noexcept{}));pre.retire(claim);pre.collect();assert(pre.reuse(target));
        target.x=17;assert(!pre.reuse(target)); // inside coverage but outside refresh guard
        auto pending=pre.request(target);assert(pre.stage(pending,prefetchWindow(target.window()),b,stop)==Stage::Ready);
        target.x=8;assert(pre.reuse(target)&&!pre.claim());pre.collect();
        auto resized=target;--resized.width;assert(!pre.reuse(resized));
        auto mismatch=target;++mismatch.revision;assert(!pre.reuse(mismatch));++target.context;assert(!pre.reuse(target));
        pre.forgetPublished();target.context=1;assert(!pre.reuse(target));
        std::puts("PASS prefetched proof: reuse only after commit, refresh guard, obsolete candidate retirement, revision/context invalidation");
    }
    {
        ViewportExchange ex;auto vector=ex.request(stamp());
        assert(ex.stage(vector,vector.stamp.window(),b,stop)==Stage::Ready);auto claim=ex.claim();assert(claim&&ex.commit(vector,[]()noexcept{}));ex.retire(claim);ex.collect();
        auto far=stamp(2);far.x=1024;auto dense=ex.request(far);OrderedBoundary proof{};
        assert(ex.stageOrdered(dense,far.window(),{},0,true,proof,stop)==Stage::Ready);claim=ex.claim();assert(claim&&ex.commitOrdered(dense,[]()noexcept{}));ex.retire(claim);ex.collect();assert(ex.densePublished(dense));
        auto next=ex.request(stamp(3));assert(ex.reuse(far));assert(!ex.retireDenseFor(next,dense)&&ex.densePublished(dense));
        next=ex.request(stamp(4));assert(ex.retireDenseFor(next,dense)&&!ex.densePublished(dense));
        dense=ex.request(far);proof={};assert(ex.stageOrdered(dense,far.window(),{},0,true,proof,stop)==Stage::Ready);claim=ex.claim();assert(claim&&ex.commitOrdered(dense,[]()noexcept{}));ex.retire(claim);ex.collect();
        ex.forgetDense(next);assert(ex.densePublished(dense));assert(ex.reuse(stamp(5))&&!ex.densePublished(dense));
        std::puts("PASS dense proof: exact mapping reuse, stale candidate cannot evict, conditional retirement, vector reuse clears proof");
    }
    auto cancelled=x.request(stamp());auto yes=[](){return true;};assert(x.stage(cancelled,cancelled.stamp.window(),b,yes)==Stage::Obsolete&&!x.claim());x.cancel();x.collect();
    std::puts("PASS viewport exchange: 500 concurrent supersession/cancellation barriers, v1 prefix rejection, forged stamp, credit, empty commit, duplicate commit rejection, explicit cancellation");
}
