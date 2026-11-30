#pragma once
#include "tablet/v1_span_vertices.hpp"
namespace engine::tablet::spans {
// Global derived spatial records contain no mesh pointer and no source
// sample history. Ordinals identify exact v1 curve/terminal packets.
struct Group {
    spatial::Box box{};
    document::Id id=0;
    document::Revision geometry=0;
    uint32_t first=0,count=0;
    bool operator==(const Group&)const=default;
    bool valid()const noexcept{return box.valid()&&id>0&&geometry>0&&count&&count<=64&&first<=maxSpans-count;}
};
inline spatial::Box outward(SpanBounds b){
    demand(valid(b));
    auto round=[](double v,bool upper){
        demand(std::abs(v)<double(std::numeric_limits<float>::max()));float f=float(v);
        if(upper?double(f)<v:double(f)>v)f=std::nextafter(f,upper?INFINITY:-INFINITY);
        demand(std::isfinite(f));return f;
    };
    return {round(b.minX,false),round(b.minY,false),round(b.maxX,true),round(b.maxY,true)};
}
inline double area(spatial::Box b)noexcept{return (double(b.maxX)-b.minX)*(double(b.maxY)-b.minY);}
inline bool encloses(spatial::Box outer,spatial::Box inner)noexcept{return outer.minX<=inner.minX&&outer.minY<=inner.minY&&outer.maxX>=inner.maxX&&outer.maxY>=inner.maxY;}
// Provisional sink: caller must discard everything on ANY failure. The
// bounded group builder does not create per-record sidecar files or meshes.
// Split adjacent spans at 64 or excessive enclosure inflation.
template<class Stop,class Read,class Emit> uint32_t verifiedGroups(const VerifiedSource& source,Stats& stats,Stop& stop,Read& next,Emit& emit){
    document::Brush brush;double dx=0,dy=0;demand(source.valid()&&document::wire::readHeader(source.header,brush,dx,dy));
    struct Sink {
        const VerifiedSource& source;Stop& stop;Emit& emit;double dx,dy;Group group{};uint32_t ordinal=0;
        void flush(){if(group.count){stopped(stop());emit(group);group={};}}
        static bool consume(void* p,const ReplaySpan& s){
            auto& self=*static_cast<Sink*>(p);
            if(s.kind!=ReplaySpan::Curve&&s.kind!=ReplaySpan::Terminal)return true;
            stopped(self.stop());demand(s.ordinal==self.ordinal&&self.ordinal<maxSpans);
            SpanBounds bounds{};V1Chord chord{};
            if(!s.chords([&](float ax,float ay,float bx,float by,float a,float b){return chordVertices(ax,ay,bx,by,a,b,self.dx,self.dy,chord,bounds);}))return false;
            SpanBounds analytic{};if(!document::spanBounds(s,self.dx,self.dy,analytic))return false;
            auto box=outward(join(bounds,analytic));auto& g=self.group;
            if(g.count&&(g.count==64||area(spatial::cover(g.box,box))>4*(area(g.box)+area(box))))self.flush();
            if(!g.count)g={box,self.source.key.id,self.source.key.geometry,self.ordinal,1};
            else{g.box=spatial::cover(g.box,box);++g.count;}++self.ordinal;return true;
        }
    } sink{source,stop,emit,dx,dy};
    replayVerified(source,stats,stop,next,&sink,Sink::consume);sink.flush();demand(sink.ordinal>0);return sink.ordinal;
}
struct StrokeGroups {
    document::Id id=0;document::Revision geometry=0;
    uint32_t totalSpans=0;
    std::span<const Group> groups{};
    bool valid()const noexcept{
        if(id<=0||geometry<=0||!totalSpans||totalSpans>maxSpans||groups.empty())return false;
        uint32_t next=0;for(const auto& g:groups){if(!g.valid()||g.id!=id||g.geometry!=geometry||g.first!=next||g.count>totalSpans-next)return false;next+=g.count;}return next==totalSpans;
    }
};
// Fixed-state comparison against a fresh canonical replay: SHA-256 of the
// ordered stroke/total sequence and a modular sum of per-group SHA-256 hashes
// (including exact float bits). The spatial tree's order is intentionally
// irrelevant. This is a corruption check, not an authenticated adversary proof.
struct CatalogProof {
    Digest groupSum{};document::SourceDigest sequence;uint64_t groups=0,strokes=0;
    void group(const Group& g)noexcept {std::array<uint8_t,40> bytes{};Writer w{bytes.data()};w.put(g.id);w.put(g.geometry);w.put(g.first);w.put(g.count);for(float f:{g.box.minX,g.box.minY,g.box.maxX,g.box.maxY})w.put(f);
        document::SourceDigest h;h.update(bytes);auto d=h.finish();unsigned carry=0;for(size_t i=0;i<d.size();++i){unsigned v=unsigned(groupSum[i])+d[i]+carry;groupSum[i]=uint8_t(v);carry=v>>8;}++groups;}
    void stroke(document::Id id,uint64_t total)noexcept {std::array<uint8_t,16> bytes{};Writer w{bytes.data()};w.put(id);w.put(total);sequence.update(bytes);++strokes;}
    bool matches(const CatalogProof& other)const noexcept{return groups==other.groups&&strokes==other.strokes&&groupSum==other.groupSum&&sequence.finish()==other.sequence.finish();}
};
// Storage-owner port: one packed span tree and counted order share one
// PageFile transaction. The caller independently validates the canonical
// revision and supplies complete old/new group sequences from that source.
// No queries are exposed for dirty generations. This is not the Android
// worker/renderer connection: that must own snapshot/request leases.
class GlobalCatalog {
    using Key=spatial::Key;using Box=spatial::Box;using Page=spatial::Page;using Work=spatial::Work;
    using Identity=spatial::GenerationIdentity;using State=spatial::GenerationState;
    using Groups=std::vector<Group,spatial::Alloc<Group>>;
    using Records=std::vector<spatial::Record,spatial::Alloc<spatial::Record>>;
    static constexpr size_t fanout=spatial::compactSpanFanout,editLimit=spatial::overlayLimit;
    static constexpr uint64_t visitLimit=8192;
    spatial::Stats& stats_;spatial::Budget budget_;spatial::PageFile file_;spatial::CompactCountedOrder order_;
    uint64_t root_=0,groups_=0;const uint64_t diskPages_;Key tail_=0;std::optional<Identity> identity_;
    bool updating_=false;
    struct Change {Group group{};bool add=false;};
    std::array<Change,editLimit> changes_{};size_t used_=0;
    struct Node {uint32_t level=0,count=0;std::array<Group,fanout+1> rows{};};
    struct Split {Group left{},right{};};
    struct Ranked {Group group{};uint64_t rank=0;};
    using RankedRows=std::vector<Ranked,spatial::Alloc<Ranked>>;
    static Box nodeBox(const Node& n){demand(n.count);Box b=n.rows[0].box;for(uint32_t i=1;i<n.count;++i)b=spatial::cover(b,n.rows[i].box);return b;}
    static Group descriptor(uint64_t page,const Node& n){return {nodeBox(n),Key(page),0,0,0};}
    static bool less(const Group& a,const Group& b)noexcept{
        if(a.id!=b.id)return a.id<b.id;
        if(a.geometry!=b.geometry)return a.geometry<b.geometry;
        if(a.first!=b.first)return a.first<b.first;
        return a.count<b.count;
    }
    static bool overlap(Box a,Box b)noexcept{return !(a.maxX<b.minX||a.minX>b.maxX||a.maxY<b.minY||a.minY>b.maxY);}
    static double margin(Box b)noexcept{return double(b.maxX)-b.minX+double(b.maxY)-b.minY;}
    Node read(uint64_t id,Work& w,int expected=-1){
        const auto& p=file_.read(id,w);demand(p.compact()&&(p.kind==spatial::SpanLeaf||p.kind==spatial::SpanBranch)&&p.parent<=16&&
            (expected<0||p.parent==uint64_t(expected)));
        Node n{};n.level=uint32_t(p.parent);n.count=p.count;
        Page::SpanLayout layout{};if(p.compressedSpan())demand(p.readSpanLayout(layout));
        for(uint32_t i=0;i<n.count;++i){spatial::Record r{};uint64_t g=0;
            if(p.compressedSpan())demand(p.decodeSpan(i,layout,r,g));else{r=p.record(i);g=p.geometryAt(i);}
            n.rows[i]={r.box,r.key,document::Revision(g),uint32_t(r.value>>32),uint32_t(r.value)};}
        return n;
    }
    static auto getRecord(const Node& n){return [&n](size_t i){const auto& g=n.rows[i];return std::pair{spatial::Record{g.box,g.id,(uint64_t(g.first)<<32)|g.count},uint64_t(g.geometry)};};}
    static bool fits(const Node& n){return bool(Page::layout(n.count,n.level==0,getRecord(n)));}
    uint64_t save(uint64_t id,const Node& n){
        demand(n.count&&n.count<=fanout&&n.level<=16);Page p{};p.encodeSpan(n.count,n.level,getRecord(n));
        if(id){file_.overwrite(id,p);return id;}return file_.write(p);
    }
    // A worst-case 448-row half fits even with no column compression.
    template<class Emit> void saveRows(std::span<const Group> rows,uint32_t level,Emit&& emit){
        demand(!rows.empty()&&rows.size()<=fanout);Node n{};n.level=level;n.count=uint32_t(rows.size());std::copy(rows.begin(),rows.end(),n.rows.begin());
        if(fits(n)){emit(save(0,n),n);return;}
        const auto middle=rows.size()/2;demand(middle>0);
        for(auto part:{rows.first(middle),rows.subspan(middle)}){n.count=uint32_t(part.size());std::copy(part.begin(),part.end(),n.rows.begin());demand(fits(n));emit(save(0,n),n);}
    }
    static auto byAxis(bool y){return [=](const Group& a,const Group& b){double x=spatial::center(a.box,y),v=spatial::center(b.box,y);return x==v?less(a,b):x<v;};}
    static void pack(Groups& rows){
        auto pages=(rows.size()-1)/fanout+1,slices=size_t(std::ceil(std::sqrt(double(pages))));
        auto stripe=((pages-1)/slices+1)*fanout;std::sort(rows.begin(),rows.end(),byAxis(false));
        for(size_t i=0;i<rows.size();i+=stripe)std::sort(rows.begin()+i,rows.begin()+std::min(i+stripe,rows.size()),byAxis(true));
    }
    template<class Stop> uint64_t buildTree(Groups& rows,Stop& stop,uint32_t startLevel=0){
        if(rows.empty())return 0;
        if(startLevel&&rows.size()==1)return uint64_t(rows[0].id);
        for(uint32_t level=startLevel;level<=16;++level){stopped(stop());pack(rows);Groups parents{spatial::Alloc<Group>(budget_)};parents.reserve((rows.size()-1)/fanout+1);
            for(size_t i=0;i<rows.size();i+=fanout){stopped(stop());saveRows(std::span<const Group>(rows).subspan(i,std::min(fanout,rows.size()-i)),level,[&](uint64_t page,const Node& n){parents.push_back(descriptor(page,n));});}
            if(parents.size()==1)return uint64_t(parents[0].id);
            rows.swap(parents);
        }throw Failure::Capacity;
    }
    template<class Stop> Node localRead(uint64_t page,Work& w,Stop& stop,int expected=-1){stopped(stop());if(++w.pages>visitLimit)throw Failure::Capacity;return read(page,w,expected);}
    template<class Stop> Split insert(uint64_t page,const Group& group,Work& w,Stop& stop,int expected=-1){
        auto n=localRead(page,w,stop,expected);
        if(!n.level)n.rows[n.count++]=group;
        else{size_t slot=0;auto score=[&](Box b){auto u=spatial::cover(b,group.box);return std::array<double,3>{area(u)-area(b),margin(u)-margin(b),area(b)};};
            for(size_t i=1;i<n.count;++i)if(score(n.rows[i].box)<score(n.rows[slot].box))slot=i;
            auto child=insert(uint64_t(n.rows[slot].id),group,w,stop,int(n.level)-1);n.rows[slot]=child.left;if(child.right.id)n.rows[n.count++]=child.right;}
        if(n.count<=fanout&&fits(n)){save(page,n);return {descriptor(page,n),{}};}
        auto bounds=nodeBox(n);bool y=double(bounds.maxY)-bounds.minY>double(bounds.maxX)-bounds.minX;std::sort(n.rows.begin(),n.rows.begin()+n.count,byAxis(y));
        Node right{};right.level=n.level;right.count=n.count/2;n.count-=right.count;std::copy_n(n.rows.begin()+n.count,right.count,right.rows.begin());
        save(page,n);auto other=save(0,right);++stats_.compact.splits;return {descriptor(page,n),descriptor(other,right)};
    }
    template<class Stop> bool erase(uint64_t page,const Group& group,Work& w,Stop& stop,Group& result,int expected=-1){
        auto n=localRead(page,w,stop,expected);bool found=false;
        if(!n.level){for(uint32_t i=0;i<n.count;++i)if(n.rows[i]==group){std::move(n.rows.begin()+i+1,n.rows.begin()+n.count,n.rows.begin()+i);--n.count;found=true;break;}}
        else for(uint32_t i=0;i<n.count;++i){if(!overlap(n.rows[i].box,group.box))continue;Group child{};
            if(!erase(uint64_t(n.rows[i].id),group,w,stop,child,int(n.level)-1))continue;
            found=true;
            if(!child.id){std::move(n.rows.begin()+i+1,n.rows.begin()+n.count,n.rows.begin()+i);--n.count;}
            else{
                n.rows[i]=child;
                auto updated=localRead(uint64_t(child.id),w,stop,int(n.level)-1);
                // Merge only an adjacent sibling if it fits; no global scan.
                if(updated.count<fanout/2&&n.count>1){auto j=i?i-1:i+1;auto other=localRead(uint64_t(n.rows[j].id),w,stop,int(n.level)-1);
                    if(updated.count+other.count<=fanout){std::copy_n(other.rows.begin(),other.count,updated.rows.begin()+updated.count);updated.count+=other.count;
                        if(fits(updated)){save(uint64_t(child.id),updated);n.rows[i]=descriptor(uint64_t(child.id),updated);
                        file_.release(uint64_t(n.rows[j].id),other.level?spatial::SpanBranch:spatial::SpanLeaf);
                        std::move(n.rows.begin()+j+1,n.rows.begin()+n.count,n.rows.begin()+j);--n.count;++stats_.compact.merges;}}}
            }break;
        }
        if(!found)return false;
        if(!n.count){file_.release(page,n.level?spatial::SpanBranch:spatial::SpanLeaf);result={};}
        else{save(page,n);result=descriptor(page,n);}return true;
    }
    template<class Stop> void applyChanges(Stop& stop){
        if(!used_)return;
        Work work{};const auto priorWrites=stats_.compact.writes.load();const auto start=Clock::now();++stats_.compact.attempts;
        try{
            file_.beginSpatialBatch();
            for(size_t i=0;i<used_;++i){stopped(stop());const auto& c=changes_[i];
                if(c.add){if(!root_){Node n{};n.count=1;n.rows[0]=c.group;root_=save(0,n);}else{auto split=insert(root_,c.group,work,stop);if(split.right.id){auto old=localRead(root_,work,stop);Node n{};n.level=old.level+1;n.count=2;n.rows[0]=split.left;n.rows[1]=split.right;root_=save(0,n);}}++groups_;}
                else{Group newRoot{};demand(root_&&groups_&&erase(root_,c.group,work,stop,newRoot));root_=uint64_t(newRoot.id);--groups_;
                    while(root_){auto n=localRead(root_,work,stop);if(!n.level||n.count!=1)break;auto old=root_;root_=uint64_t(n.rows[0].id);file_.release(old,spatial::SpanBranch);++stats_.compact.merges;}}
            }
            file_.finishSpatialBatch(stop);++stats_.compact.success;stats_.compact.rows+=used_;used_=0;
        }catch(...){++stats_.compact.failed;throw;}
        stats_.compact.visits+=work.pages;stats_.compact.compactWrites+=stats_.compact.writes.load()-priorWrites;
        const auto ns=elapsed(start);stats_.compact.ns+=ns;peak(stats_.compact.maxNs,ns);
    }
    void stage(const StrokeGroups& stroke,bool add,document::Revision limit){
        demand(updating_&&stroke.valid()&&stroke.geometry<=limit);
        if(stroke.groups.size()>editLimit-used_)throw Failure::Capacity;
        for(const auto& group:stroke.groups)changes_[used_++]={group,add};
    }
    void commit(const Identity& identity,Key tail){
        demand(bool(order_.count())==bool(root_)&&bool(root_)==bool(groups_)&&bool(tail)==bool(root_));Work w{};
        if(tail)demand(order_.rank(tail,w,false)==order_.count());
        State s{};s.identity=identity;s.spatialRoot=root_;s.sequenceRoot=order_.sequenceRoot();s.locatorRoot=order_.locatorRoot();s.count=order_.count();s.tail=tail;s.spanGroups=groups_;s.indexKind=2;
        file_.publish(s);tail_=tail;identity_=identity;updating_=false;stats_.ready=1;stats_.baseRows=groups_;
    }
    template<class Stop,class Emit> void visit(uint64_t page,spatial::Window window,Work& work,Stop& stop,Emit& emit,int expected=-1){
        stopped(stop());if(++work.pages>diskPages_)throw Failure::Capacity;auto n=read(page,work,expected);
        for(uint32_t i=0;i<n.count;++i){stopped(stop());++work.tests;const auto& g=n.rows[i];if(!window.hits(g.box))continue;
            if(n.level)visit(uint64_t(g.id),window,work,stop,emit,int(n.level)-1);else emit(g);}
    }
    template<class Stop,class Mark,class Emit> Box audit(uint64_t page,Work& work,Stop& stop,Mark& mark,Emit& emit,int expected=-1){
        stopped(stop());mark(page);auto n=read(page,work,expected);
        for(uint32_t i=0;i<n.count;++i){const auto& g=n.rows[i];if(n.level)demand(encloses(g.box,audit(uint64_t(g.id),work,stop,mark,emit,int(n.level)-1)));else emit(g);}
        return nodeBox(n);
    }
    static bool rankLess(const Ranked& a,const Ranked& b){return a.rank!=b.rank?a.rank<b.rank:less(a.group,b.group);}
    void failed(Failure f)noexcept{switch(f){case Failure::Io:++stats_.ioFaults;break;case Failure::Capacity:case Failure::OverlayFull:++stats_.capacity;break;case Failure::Invalid:++stats_.invalid;break;case Failure::Cancelled:++stats_.cancelled;break;}reset();}
public:
    enum class Result {Ok,Unavailable,Cancelled,Overflow};
    // Allocate request-owned hit storage against the same index scratch ledger.
    using QueryRows=std::vector<Group,spatial::Alloc<Group>>;
    QueryRows queryRows(size_t n){QueryRows out{spatial::Alloc<Group>(budget_)};out.resize(n);return out;}
    explicit GlobalCatalog(spatial::Stats& stats,spatial::PageBacking& backing,bool(*admits)(size_t)=nullptr,uint64_t ram=spatial::ramLimit,uint64_t disk=spatial::diskLimit):stats_(stats),budget_{stats,admits,ram},file_(stats,std::min(disk,spatial::maxIndexBytes),&backing),order_(file_,budget_,stats.order),diskPages_(std::min(disk,spatial::maxIndexBytes)/spatial::pageBytes){}
    GlobalCatalog(const GlobalCatalog&)=delete;GlobalCatalog& operator=(const GlobalCatalog&)=delete;
    ~GlobalCatalog(){reset();}
    bool ready()const noexcept{return identity_.has_value()&&!updating_;}
    uint64_t groups()const noexcept{return groups_;}
    void reset()noexcept{identity_.reset();updating_=false;used_=0;root_=groups_=0;tail_=0;order_.reset();file_.reset();stats_.ready=stats_.baseRows=0;}
    // enumerate invokes emitStroke(id, geometry, produceGroups). produceGroups
    // invokes a provisional group sink and returns the verified total spans.
    template<class Stop,class Enumerate> bool rebuild(const Identity& identity,size_t strokes,Stop& stop,Enumerate& enumerate)noexcept{
        reset();try{
            demand(identity.valid());
            auto pagesFor=[](uint64_t rows,uint64_t cap){uint64_t pages=0;while(rows){rows=(rows-1)/cap+1;pages+=rows;if(rows==1)break;}return pages;};
            // Even one group per stroke must fit, before changing backing.
            if(strokes>diskPages_*fanout||pagesFor(strokes,fanout)+pagesFor(strokes,spatial::compactSequenceFanout)+pagesFor(strokes,spatial::compactLocatorFanout)>diskPages_)throw Failure::Capacity;
            file_.create("",0);auto lessX=byAxis(false);
            spatial::PackedRuns<Group,fanout,decltype(lessX)> runs(budget_,lessX);Key tail=0;
            auto writeRun=[&](std::span<const Group> rows,auto page){saveRows(rows,0,[&](uint64_t id,const Node&){page(id);});};
            auto orderInput=[&](auto append){size_t seen=0;
                auto emitStroke=[&](Key id,document::Revision geometry,auto&& produce){stopped(stop());demand(id>0&&geometry>0&&geometry<=identity.revision&&seen<strokes);uint32_t next=0;
                    auto emitGroup=[&](const Group& group){demand(group.valid()&&group.id==id&&group.geometry==geometry&&group.first==next);next+=group.count;
                        if(pagesFor(runs.count()+1,fanout)+pagesFor(strokes,spatial::compactSequenceFanout)+pagesFor(strokes,spatial::compactLocatorFanout)>diskPages_)throw Failure::Capacity;
                        runs.add(group,writeRun,stop);};
                    auto total=produce(emitGroup);demand(next&&next==total);append(id,next);tail=id;++seen;};
                return enumerate(emitStroke)&&seen==strokes;};
            order_.buildStreaming(strokes,stop,orderInput);groups_=runs.count();
            if(groups_){
                // Exact STR order: merge sorted X runs, sort one Y stripe,
                // immediately recycle consumed pages. No whole-catalog sort.
                const auto pages=(groups_-1)/fanout+1,slices=uint64_t(std::ceil(std::sqrt(double(pages))));
                const size_t stripe=size_t(((pages-1)/slices+1)*fanout);
                Groups rows{spatial::Alloc<Group>(budget_)},parents{spatial::Alloc<Group>(budget_)};rows.reserve(stripe);parents.reserve(size_t(pages));
                Work w{};auto readRun=[&](uint64_t page,std::span<Group> out){auto n=read(page,w,0);std::copy_n(n.rows.begin(),n.count,out.begin());file_.release(page,spatial::SpanLeaf);return size_t(n.count);};
                auto flush=[&]{std::sort(rows.begin(),rows.end(),byAxis(true));for(size_t i=0;i<rows.size();i+=fanout){stopped(stop());saveRows(std::span<const Group>(rows).subspan(i,std::min(fanout,rows.size()-i)),0,[&](uint64_t page,const Node& n){parents.push_back(descriptor(page,n));});}rows.clear();};
                auto emit=[&](const Group& g){rows.push_back(g);if(rows.size()==stripe)flush();};
                runs.drain(writeRun,readRun,emit,stop);if(!rows.empty())flush();demand(parents.size()>=pages);root_=buildTree(parents,stop,1);
            }
            stopped(stop());commit(identity,tail);++stats_.builds;return true;
        }catch(Failure f){failed(f);}catch(const std::bad_alloc&){failed(Failure::Capacity);}catch(...){failed(Failure::Invalid);}return false;
    }
    template<class Stop> bool open(const Identity& identity,Stop& stop,const CatalogProof* expected=nullptr)noexcept{
        reset();try{auto s=file_.reopen(identity);if(!s)return false;demand(s->indexKind==2);
            std::vector<uint8_t,spatial::Alloc<uint8_t>> marked(spatial::indexBitmapBytes(s->pages),0,spatial::Alloc<uint8_t>(budget_));uint64_t pages=0;Work w{};auto mark=[&](uint64_t page){demand(page&&page<=s->pages&&spatial::testAndSet(marked,page));++pages;};
            // First walk proves all spatial pages reachable exactly once,
            // checks parent bounds and counts. Then bounded ID windows prove
            // exact canonical ordinal coverage (including duplicate/gap
            // rejection) without allocating a record per catalog group.
            CatalogProof proof{};uint64_t spatialGroups=0;auto countGroup=[&](const Group& g){demand(g.geometry<=identity.revision&&++spatialGroups<=s->spanGroups);if(expected)proof.group(g);};
            if(s->spatialRoot)audit(s->spatialRoot,w,stop,mark,countGroup);
            demand(spatialGroups==s->spanGroups);
            struct Coverage {Key id;document::Revision geometry=0;uint32_t total=0,seen=0;size_t offset=0;};
            // Scale the bounded verification window within the existing
            // charged index budget. At 8 MiB the original limits remain;
            // at 32 MiB fewer complete spatial scans reduce reopen I/O.
            const size_t idLimit=size_t(std::max<uint64_t>(1,std::min<uint64_t>(262144,budget_.limit/4/sizeof(Coverage))));
            const size_t wordLimit=size_t(std::max<uint64_t>((maxSpans+63)/64,
                std::min<uint64_t>({524288,budget_.limit/8/sizeof(uint64_t),std::max<uint64_t>(131072,std::min<uint64_t>(s->count,idLimit)*2)})));
            std::vector<Coverage,spatial::Alloc<Coverage>> coverage{spatial::Alloc<Coverage>(budget_)};
            std::vector<uint64_t,spatial::Alloc<uint64_t>> bits{spatial::Alloc<uint64_t>(budget_)};
            coverage.reserve(size_t(std::min<uint64_t>(s->count,idLimit)));bits.reserve(s->count?wordLimit:0);
            uint64_t matched=0,verifiedIds=0;
            auto scan=[&](auto&& self,uint64_t page,int expected,auto& consume)->void{
                stopped(stop());auto n=read(page,w,expected);
                for(uint32_t i=0;i<n.count;++i){if((i&63)==0)stopped(stop());if(n.level)self(self,uint64_t(n.rows[i].id),int(n.level)-1,consume);else consume(n.rows[i]);}
            };
            auto flush=[&]{if(coverage.empty())return;
                auto consume=[&](const Group& g){if(g.id<coverage.front().id||g.id>coverage.back().id)return;
                    auto it=std::lower_bound(coverage.begin(),coverage.end(),g.id,[](const Coverage& c,Key id){return c.id<id;});
                    demand(it!=coverage.end()&&it->id==g.id&&g.first<=it->total&&g.count<=it->total-g.first);
                    if(!it->geometry)it->geometry=g.geometry;
                    demand(it->geometry==g.geometry&&it->seen<=it->total-g.count);
                    // An interval group is at most 64 bits; it touches at
                    // most two words. Reject any overlap before marking.
                    const auto off=it->offset+g.first/64;const auto shift=g.first%64;
                    const auto first=std::min(g.count,64u-shift);const auto rest=g.count-first;
                    const uint64_t lo=(first==64?UINT64_MAX:((uint64_t(1)<<first)-1))<<shift;
                    demand((bits[off]&lo)==0);bits[off]|=lo;
                    if(rest){const auto hi=(uint64_t(1)<<rest)-1;demand((bits[off+1]&hi)==0);bits[off+1]|=hi;}
                    it->seen+=g.count;++matched;
                };
                scan(scan,s->spatialRoot,-1,consume);
                for(const auto& c:coverage){stopped(stop());demand(c.seen==c.total&&c.geometry>0);}
                verifiedIds+=coverage.size();coverage.clear();bits.clear();
            };
            auto addId=[&](Key id,uint64_t total){demand(total&&total<=maxSpans);const size_t words=size_t((total+63)/64);
                if(coverage.size()==idLimit||bits.size()+words>wordLimit)flush();
                demand(words<=wordLimit);coverage.push_back({id,0,uint32_t(total),0,bits.size()});bits.resize(bits.size()+words,0);};
            auto onSequence=[&](Key id,uint64_t total){if(expected)proof.stroke(id,total);};
            order_.restore(s->sequenceRoot,s->locatorRoot,size_t(s->count),s->tail,s->sequencePages,s->locatorPages,mark,stop,w,true,addId,onSequence);flush();
            if(expected)demand(proof.matches(*expected));
            demand(verifiedIds==s->count&&matched==s->spanGroups);
            uint64_t free=s->freeHead,n=0;while(free){stopped(stop());mark(free);const auto& p=file_.read(free,w);demand(p.kind==spatial::FreePage);free=p.parent;++n;}
            demand(n==s->freePages&&pages==s->pages);stopped(stop());root_=s->spatialRoot;groups_=s->spanGroups;tail_=s->tail;identity_=identity;stats_.ready=1;stats_.baseRows=groups_;return true;
        }catch(Failure f){failed(f);}catch(const std::bad_alloc&){failed(Failure::Capacity);}catch(...){failed(Failure::Invalid);}return false;
    }
    class Editor {
        GlobalCatalog& c_;const Identity& before_;const Identity& after_;Work w_{};
        friend class GlobalCatalog;
        Editor(GlobalCatalog& c,const Identity& b,const Identity& a):c_(c),before_(b),after_(a){}
    public:
        // Caller provides complete sequences generated from the old/new
        // validated canonical records. No untrusted caller or UI can supply
        // these. Missing old ranges and a truncated old ordinal sequence
        // are rejected using the persisted per-stroke total. The storage
        // adapter still attests the new total from verified canonical input.
        void remove(const StrokeGroups& old){demand(c_.order_.leafValue(old.id,w_)==old.totalSpans);c_.stage(old,false,before_.revision);c_.order_.remove(old.id,w_);}
        void insertAfter(Key previous,const StrokeGroups& added){c_.stage(added,true,after_.revision);c_.order_.insertAfter(previous,added.id,w_,added.totalSpans);}
        void replace(const StrokeGroups& old,const StrokeGroups& added){demand(old.id==added.id&&added.geometry>=old.geometry);demand(c_.order_.leafValue(old.id,w_)==old.totalSpans);c_.stage(old,false,before_.revision);c_.stage(added,true,after_.revision);c_.order_.replaceLeafValue(added.id,added.totalSpans,w_);}
    };
    template<class Stop,class Edit> bool edit(const Identity& before,const Identity& after,Key newTail,Stop& stop,Edit& editFn)noexcept{
        if(!ready()||*identity_!=before||!after.valid()||after.document!=before.document||before.revision==INT64_MAX||after.revision!=before.revision+1)return false;
        try{stopped(stop());updating_=true;Editor editor(*this,before,after);editFn(editor);stopped(stop());applyChanges(stop);stopped(stop());commit(after,newTail);++stats_.incremental;return true;}
        catch(Failure f){failed(f);}catch(const std::bad_alloc&){failed(Failure::Capacity);}catch(...){failed(Failure::Invalid);}return false;
    }
    // Bounded continuation for over-budget views. The cursor is tied to one
    // audited generation and query window. A max heap retains the earliest
    // remaining groups, independent of spatial traversal order. This exact
    // fallback rescans spatial hits per page; it is not an interactive guarantee.
    class OrderedCursor {
        friend class GlobalCatalog;
        Identity identity_{}; spatial::Window window_{};
        uint64_t rank_=0; Group last_{}; bool done_=false,reverse_=false;
        OrderedCursor(Identity identity,spatial::Window window,bool reverse):identity_(identity),window_(window),reverse_(reverse){}
    public:
        bool done()const noexcept{return done_;}
    };
    std::optional<OrderedCursor> beginOrdered(const Identity& identity,spatial::Window window,bool reverse=false)const noexcept{
        if(!ready()||*identity_!=identity||!window.valid())return {};
        return OrderedCursor(identity,window,reverse);
    }
    template<class Stop> Result nextOrdered(OrderedCursor& cursor,std::span<Group> out,size_t& count,Stop& stop)noexcept{
        count=0;
        if(!ready()||*identity_!=cursor.identity_||!cursor.window_.valid()||out.empty())return Result::Unavailable;
        try{
            stopped(stop());if(cursor.done_)return Result::Ok;
            Work w{};RankedRows staged{spatial::Alloc<Ranked>(budget_)};staged.reserve(out.size());
            bool more=false;
            // Reverse only stroke rank, not intervals within a stroke: the
            // eraser accumulates exposed path coverage from topmost ink.
            auto before=[&](const Ranked& a,const Ranked& b){return a.rank!=b.rank?
                (cursor.reverse_?a.rank>b.rank:a.rank<b.rank):less(a.group,b.group);};
            auto select=[&](const Ranked& candidate){
                const auto& group=candidate.group;const auto rank=candidate.rank;
                if(cursor.rank_&&(cursor.reverse_?rank>cursor.rank_:rank<cursor.rank_))return;
                if(cursor.rank_&&rank==cursor.rank_){
                    demand(group.id==cursor.last_.id&&group.geometry==cursor.last_.geometry);
                    if(group.first<cursor.last_.first+cursor.last_.count){
                        demand(group.first+group.count<=cursor.last_.first+cursor.last_.count);return;
                    }
                }
                if(staged.size()<out.size()){staged.push_back(candidate);std::push_heap(staged.begin(),staged.end(),before);}
                else {more=true;if(before(candidate,staged.front())){
                    std::pop_heap(staged.begin(),staged.end(),before);staged.back()=candidate;
                    std::push_heap(staged.begin(),staged.end(),before);
                }}
            };
            // Resolve a bounded block of spatial hits by locator and sequence
            // leaf, instead of re-reading random counted-tree paths per hit.
            constexpr size_t rankBlock=8192;
            RankedRows block{spatial::Alloc<Ranked>(budget_)};block.reserve(rankBlock);
            auto flush=[&]{
                if(block.empty())return;
                std::sort(block.begin(),block.end(),[](const Ranked& a,const Ranked& b){return less(a.group,b.group);});
                Key previousId=0;uint64_t leaf=0;
                for(auto& row:block){stopped(stop());if(row.group.id!=previousId){previousId=row.group.id;leaf=order_.leafFor(previousId,w);}row.rank=leaf;}
                std::sort(block.begin(),block.end(),[](const Ranked& a,const Ranked& b){return a.rank!=b.rank?a.rank<b.rank:less(a.group,b.group);});
                for(size_t i=0;i<block.size();){
                    stopped(stop());const auto leafId=block[i].rank;const auto positions=order_.leafRanks(leafId,w);
                    Key previous=0;uint64_t rank=0;
                    do{stopped(stop());auto& row=block[i];if(row.group.id!=previous){
                        previous=row.group.id;auto it=std::find(positions.ids.begin(),positions.ids.begin()+positions.count,previous);
                        demand(it!=positions.ids.begin()+positions.count);rank=positions.prefix+uint64_t(it-positions.ids.begin())+1;
                    }row.rank=rank;select(row);++i;}while(i<block.size()&&block[i].rank==leafId);
                }
                block.clear();
            };
            auto emit=[&](const Group& group){demand(group.valid()&&group.geometry<=cursor.identity_.revision);block.push_back({group,0});if(block.size()==rankBlock)flush();};
            if(root_)visit(root_,cursor.window_,w,stop,emit);
            flush();
            std::sort_heap(staged.begin(),staged.end(),before);
            for(size_t i=1;i<staged.size();++i){const auto& a=staged[i-1];const auto& b=staged[i];
                if(a.rank==b.rank)demand(a.group.id==b.group.id&&a.group.geometry==b.group.geometry&&a.group.first+a.group.count<=b.group.first);
            }
            stopped(stop());
            for(size_t i=0;i<staged.size();++i)out[i]=staged[i].group;
            if(!staged.empty()){cursor.rank_=staged.back().rank;cursor.last_=staged.back().group;}
            cursor.done_=!more;count=staged.size();w.record(stats_);++stats_.queries;return Result::Ok;
        }catch(Failure f){if(f==Failure::Cancelled){++stats_.cancelled;return Result::Cancelled;}if(f==Failure::Capacity){++stats_.capacity;return Result::Overflow;}failed(f);}
        catch(const std::bad_alloc&){++stats_.capacity;return Result::Overflow;}catch(...){failed(Failure::Invalid);}return Result::Unavailable;
    }
    template<class Stop> Result query(const Identity& identity,spatial::Window window,std::span<Group> out,size_t& count,Stop& stop)noexcept{
        count=0;if(!ready()||*identity_!=identity||!window.valid())return Result::Unavailable;
        try{stopped(stop());Work w{};RankedRows staged{spatial::Alloc<Ranked>(budget_)};
            auto emit=[&](const Group& group){if(staged.size()==out.size())throw Failure::Capacity;demand(group.geometry<=identity.revision);staged.push_back({group,0});};
            if(root_)visit(root_,window,w,stop,emit);
            std::sort(staged.begin(),staged.end(),[](const Ranked& a,const Ranked& b){return less(a.group,b.group);});Key id=0;uint64_t rank=0;
            for(auto& g:staged){stopped(stop());if(g.group.id!=id){id=g.group.id;rank=order_.rank(id,w);}g.rank=rank;}
            std::sort(staged.begin(),staged.end(),rankLess);
            for(size_t i=1;i<staged.size();++i){const auto& a=staged[i-1];const auto& b=staged[i];if(a.rank==b.rank)demand(a.group.id==b.group.id&&a.group.geometry==b.group.geometry&&a.group.first+a.group.count<=b.group.first);}
            stopped(stop());for(size_t i=0;i<staged.size();++i)out[i]=staged[i].group;count=staged.size();w.record(stats_);++stats_.queries;return Result::Ok;
        }catch(Failure f){if(f==Failure::Cancelled){++stats_.cancelled;return Result::Cancelled;}if(f==Failure::Capacity){++stats_.capacity;return Result::Overflow;}failed(f);}
        catch(const std::bad_alloc&){++stats_.capacity;return Result::Overflow;}catch(...){failed(Failure::Invalid);}return Result::Unavailable;
    }
};
}
