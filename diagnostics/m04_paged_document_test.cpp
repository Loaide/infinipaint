#include "document/paged_document.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <random>
#include <set>
using namespace engine::document;
static Uuid doc{83,4};
static Value value(unsigned n=1,double offset=0,float opacity=1){
    engine::input::RawInputStroke raw;raw.reserve(n);
    for(unsigned i=0;i<n;++i)raw.push_back({{offset+double(i),double(i%5)},double(i+1),.8f,0,0});
    Brush brush;brush.rgba[3]=opacity;return {std::make_shared<const Ink>(std::move(raw),brush)};
}
struct Mirror final:PagedSource {
    std::map<Id,Record> rows;PagedRoot root{doc};size_t metadataReads=0,payloadReads=0;bool fail=false;
    Status read(Id id,bool payload,size_t maxBytes,Record& out)override {
        if(payload)++payloadReads;else ++metadataReads;
        if(fail)return Status::Invalid;
        auto it=rows.find(id);if(it==rows.end())return Status::Invalid;
        if(payload&&it->second.value.ink->samples.capacity()*sizeof(engine::input::RawInputPoint)+sizeof(Ink)+sizeof(Record)+128>maxBytes)return Status::HistoryLimit;
        out=it->second;if(!payload)out.value={};return Status::Ok;
    }
    void appendInitial(Id id,Value v,Revision rev){assert(id>0);rows.emplace(id,Record{std::move(v),root.tail,0,rev,rev});if(root.tail)rows.at(root.tail).next=id;else root.head=id;root.tail=id;++root.count;root.revision=rev;root.ceiling=std::max(root.ceiling,id);}
    void remove(Id id){auto it=rows.find(id);if(it==rows.end())return;auto r=it->second;(r.prev?rows.at(r.prev).next:root.head)=r.next;(r.next?rows.at(r.next).prev:root.tail)=r.prev;rows.erase(it);--root.count;}
    void apply(const ChangeSet& s){
        assert(s.document==root.doc&&s.base==root.revision);
        if(!s.count){rows.clear();root.head=root.tail=0;root.count=0;}
        else {
            std::map<Id,const ChangedRow*> insert;
            for(auto& r:s.rows){assert(r.payloadChanged);remove(r.id);if(r.present)insert.emplace(r.id,&r);}
            size_t inserted=0;
            for(auto [id,r]:insert){(void)id;if(insert.contains(r->prev))continue;
                while(r){assert(r->id>0&&r->value.ink&&r->geometry>0&&r->geometry<=s.base+1);
                    Id next=r->prev?rows.at(r->prev).next:root.head;
                    assert(rows.emplace(r->id,Record{r->value,r->prev,next,s.base+1,r->geometry}).second);
                    (r->prev?rows.at(r->prev).next:root.head)=r->id;(next?rows.at(next).prev:root.tail)=r->id;++root.count;++inserted;
                    auto it=insert.find(r->next);r=it==insert.end()?nullptr:it->second;
                    assert(inserted<=insert.size());
                }
            }
            assert(inserted==insert.size());
            for(auto [id,r]:insert)assert(rows.at(id).prev==r->prev&&rows.at(id).next==r->next);
        }
        assert(root.head==s.head&&root.tail==s.tail&&root.count==s.count&&root.count==rows.size());++root.revision;
    }
    std::vector<Id> order()const {std::vector<Id> ids;Id id=root.head,prev=0;while(id){const auto& r=rows.at(id);assert(r.prev==prev&&ids.size()<rows.size());ids.push_back(id);prev=id;id=r.next;}assert(prev==root.tail&&ids.size()==root.count);return ids;}
};
static void drain(PagedDocument& p,Mirror& m){while(auto token=p.nextSave()){m.apply(*token);assert(p.acknowledge(token));assert(!p.acknowledge(token));}assert(p.durable()==m.root.revision&&p.durable()==p.root().revision);}
static void compare(const PagedDocument& p,const Document& d,const Mirror& m){assert(p.root().head==d.first()&&p.root().tail==d.last()&&p.root().count==d.size()&&p.root().revision==d.revision());assert(m.root.head==d.first()&&m.root.tail==d.last()&&m.root.count==d.size()&&m.root.revision==d.revision());for(Id id:m.order()){auto r=d.find(id);assert(r);auto& v=m.rows.at(id);assert(r->prev==v.prev&&r->next==v.next&&r->content==v.content&&r->geometry==v.geometry&&r->value.ink==v.value.ink&&r->value.dx==v.value.dx&&r->value.dy==v.value.dy&&r->value.rgba()==v.value.rgba());}}
static void randomCampaign(){size_t steps=0;
    for(unsigned seed=0;seed<64;++seed){std::mt19937 rng(seed+1234);Mirror m;Document d(doc);
        for(Id id=1;id<=9;++id){auto v=value(1+id%4,double(id));assert(d.restore(id,id-1,v,1,1,1,9)==Status::Ok);m.appendInitial(id,v,1);}
        assert(d.finishRestore(1,9)==Status::Ok);PagedDocument p(m.root);assert(p.grant(10,100000)&&d.grant(10,100000));m.root.ceiling=100000;
        for(unsigned i=0;i<300;++i){auto ids=m.order();auto rev=d.revision();unsigned action=unsigned(rng()%9);Status a=Status::Invalid,b=Status::Invalid;
            if(action==0||(ids.empty()&&action<5)){auto v=value(1+rng()%10,double(rng()%100));assert(p.reserveStroke()==d.reserveStroke());if(i%17==0){p.cancelStroke();d.cancelStroke();continue;}a=d.commitStroke(v);b=p.commitStroke(v);}
            else if(action==1){Id predecessor=ids[rng()%ids.size()];std::array<Edit,1> e{{{Edit::InsertAfter,predecessor,value(2,rng()%100)}}};a=d.edit(rev,e);b=p.edit(rev,e,m);}
            else if(action==2){Id id=ids[rng()%ids.size()];std::array<Edit,1> e{{{Edit::Remove,id,{}}}};a=d.edit(rev,e);b=p.edit(rev,e,m);}
            else if(action==3||action==4){Id id=ids[rng()%ids.size()];auto v=d.find(id)->value;if(action==3)v.dy+=1.25;else{auto rgba=v.rgba();rgba[3]=float(rng()%100)/100;v.tint=rgba;}
                std::array<Edit,1> e{{{Edit::Replace,id,v}}};a=d.edit(rev,e);b=p.edit(rev,e,m);}
            else if(action==5){a=d.undo(rev);b=p.undo(rev,&m);}
            else if(action==6){a=d.redo(rev);b=p.redo(rev,&m);}
            else if(action==7){a=d.clear(rev);b=p.clear(rev,m);}
            else if(ids.size()>=3){size_t pos=rng()%(ids.size()-2);Id prev=pos?ids[pos-1]:0;std::array<Edit,3> e{{{Edit::Remove,ids[pos],{}},{Edit::Remove,ids[pos+1],{}},{Edit::InsertAfter,prev,value(5,rng()%100)}}};a=d.edit(rev,e);b=p.edit(rev,e,m);}
            else continue;
            if(a!=b){std::fprintf(stderr,"seed=%u step=%u action=%u oracle=%d paged=%d\n",seed,i,action,int(a),int(b));std::abort();}
            drain(p,m);compare(p,d,m);++steps;
        }
    }
    std::printf("PASS paged edit oracle: 64 seeds, %zu transitions, exact linked order, geometry/content revisions, payloads, append/remove/replace/splice/Clear/undo/redo and cancellation\n",steps);
}
static void locality(){
    // Synthetic million-root: source exposes only three touched rows and no
    // unrelated data. Append and append undo/redo must not read anything.
    struct Sparse final:PagedSource{size_t reads=0,payload=0;Status read(Id id,bool p,size_t,Record& out)override{++reads;payload+=p;assert(id>=499999&&id<=500001);out={p?value():Value{},id-1,id+1,1,1};return Status::Ok;}} source;
    PagedDocument p({doc,1,1,1000000,1000000,1000000});assert(p.grant(1000001,1001000));auto v=value(2);
    for(int i=0;i<32;++i){assert(p.reserveStroke()==Status::Ok);assert(p.commitStroke(v)==Status::Ok);}
    assert(p.root().count==1000032&&p.durable()==1&&p.pendingCount()==32&&source.reads==0);
    assert(p.reserveStroke()==Status::QueueLimit&&p.undo(p.root().revision)==Status::QueueLimit);
    while(auto token=p.nextSave())assert(p.acknowledge(token));
    assert(p.undo(p.root().revision)==Status::Ok&&p.redo(p.root().revision)==Status::Ok&&source.reads==0);
    while(auto token=p.nextSave())assert(p.acknowledge(token));
    auto rev=p.root().revision;assert(p.clear(rev,source)==Status::HistoryLimit&&source.reads==0&&p.root().revision==rev);
    Edit e{Edit::Remove,500000,{}};assert(p.edit(rev,std::span(&e,1),source)==Status::Ok&&source.reads==3&&source.payload==1);
    auto change=p.nextSave();assert(change&&change->rows.size()==1&&!change->rows[0].present&&change->count==1000031);
    assert(p.acknowledge(change)&&p.undo(p.root().revision)==Status::Ok&&p.redo(p.root().revision)==Status::Ok&&source.reads==3);
    while(auto token=p.nextSave())assert(p.acknowledge(token));
    std::printf("PASS million-root edit locality: no source reads for append/undo/redo, exactly 3 touched reads/1 payload for middle remove, 32-slot backpressure, oversized Clear preflight, pending/history bytes=%zu/%zu\n",p.pendingBytes(),p.historyBytes());
}
static void failures(){Mirror m;m.appendInitial(1,value(),1);m.appendInitial(2,value(),1);PagedDocument p(m.root,{2,4096},4096);assert(p.grant(3,100));m.root.ceiling=100;
    auto rev=p.root().revision;Edit e{Edit::Remove,1,{}};m.fail=true;assert(p.edit(rev,std::span(&e,1),m)==Status::Invalid&&p.root().revision==rev&&!p.nextSave()&&p.historyBytes()==0);m.fail=false;
    assert(p.edit(rev,std::span(&e,1),m)==Status::Ok);assert(p.edit(p.root().revision,std::span(&e,1),m)==Status::Conflict);drain(p,m);assert(p.undo(p.root().revision)==Status::Ok);drain(p,m);
    assert(p.reserveStroke()==Status::Ok&&!p.acceptsStrokeCapacity(1000000));auto id=p.nextId();p.cancelStroke();assert(p.nextId()==id);
    assert(p.reserveStroke()==Status::Ok);assert(p.commitStroke(value())==Status::Ok);drain(p,m);assert(p.redo(p.root().revision)==Status::Empty);
    auto bad=std::make_shared<ChangeSet>();bad->document=doc;bad->base=p.durable();assert(!p.acknowledge(bad));
    std::puts("PASS paged admission: failed source, pinned revision conflict, undo, cancel burns reserved identity, oversize history, redo branch and foreign ack rejection");
}
int main(){randomCampaign();locality();failures();}
