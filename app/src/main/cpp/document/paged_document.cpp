#include "document/paged_document.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace engine::document {
namespace {
constexpr size_t payloadOverhead=sizeof(Ink)+sizeof(Record)+16*sizeof(void*);
size_t charge(const Value& v) noexcept {
    if(!v.ink)return 0;
    auto n=v.ink->samples.capacity();return n>(SIZE_MAX-payloadOverhead)/sizeof(input::RawInputPoint)?SIZE_MAX:payloadOverhead+n*sizeof(input::RawInputPoint);
}
bool valid(const Value& v) noexcept {return v.ink&&v.ink->valid()&&std::isfinite(v.dx)&&std::isfinite(v.dy)&&
    std::all_of(v.rgba().begin(),v.rgba().end(),[](float a){return a>=0&&a<=1;});}
bool sameGeometry(const Value& a,const Value& b) noexcept {return a.ink==b.ink&&a.dx==b.dx&&a.dy==b.dy;}
bool add(size_t& total,size_t n,size_t cap) noexcept {if(total>cap||n>cap-total)return false;total+=n;return true;}
}
bool PagedRoot::valid()const noexcept{return std::any_of(doc.begin(),doc.end(),[](auto b){return b!=0;})&&revision>=0&&ceiling>=0&&
    count<=uint64_t(ceiling)&&(count?(head>0&&tail>0&&head<=ceiling&&tail<=ceiling&&(count==1)==(head==tail)):(!head&&!tail));}
PagedDocument::PagedDocument(PagedRoot root,Budget budget,size_t saveBytes):root_(root),durable_(root.revision),issued_(root.ceiling),grantEnd_(root.ceiling),budget_(budget),saves_(saveBytes){
    if(!root.valid()||(root.count&&!root.revision))throw std::invalid_argument("Invalid paged root");
}
bool PagedDocument::grant(Id first,Id last)noexcept {
    if(stroke_||first<=grantEnd_||last<first||issued_!=grantEnd_)return false;
    issued_=first-1;grantEnd_=last;root_.ceiling=last;return true;
}
Status PagedDocument::reserveStroke(){
    if(stroke_)return Status::Conflict;
    if(!canAllocate()||root_.revision==INT64_MAX||root_.count==SIZE_MAX)return Status::Exhausted;
    if(!budget_.groups||budget_.bytes<sizeof(Group)+sizeof(Patch)+payloadOverhead+sizeof(input::RawInputPoint))return Status::HistoryLimit;
    if(!saves_.admitStroke())return Status::QueueLimit;
    try {
        Group g;g.before=root_;g.after=root_;g.patches.reserve(1);g.patches.push_back({issued_+1,{},Record{{},root_.tail,0},true});
        g.charge=sizeof(Group)+g.patches.capacity()*sizeof(Patch);history_.emplace_back();stroke_.emplace(std::move(g));++issued_;return Status::Ok;
    }catch(const std::bad_alloc&){saves_.cancelStroke();return Status::Memory;}
}
bool PagedDocument::acceptsStrokeCapacity(size_t n)noexcept {
    return stroke_&&n<=1000000&&stroke_->charge<=budget_.bytes&&payloadOverhead<=budget_.bytes-stroke_->charge&&
        n<=(budget_.bytes-stroke_->charge-payloadOverhead)/sizeof(input::RawInputPoint)&&saves_.growStroke(n*sizeof(input::RawInputPoint));
}
Status PagedDocument::enqueue(const Group& group,bool forward,bool reservation,PagedSource* current){
    const auto& target=forward?group.after:group.before;
    auto row=[&](const Patch& p){const auto& r=forward?p.after:p.before;
        if(!r)return ChangedRow{p.id,0,0,false,true,{},0};
        return ChangedRow{p.id,r->prev,r->next,true,true,r->value,p.geometry?root_.revision+1:r->geometry};};
    if(reservation){if(group.patches.size()!=1)return Status::Invalid;const auto r=row(group.patches.front());
        return saves_.preparePaged(root_.doc,root_.revision,target.head,target.tail,target.count,std::span(&r,1),true);}
    try {
        std::vector<ChangedRow> rows;rows.reserve(group.patches.size());
        for(const auto& p:group.patches){auto r=row(p);
            if(!p.geometry&&current){
                Record actual{};auto status=current->read(p.id,false,0,actual);if(status!=Status::Ok)return status;
                if(actual.value.ink||actual.geometry<=0||actual.content<actual.geometry||actual.content>root_.revision)return Status::Invalid;
                r.geometry=actual.geometry;
            }
            rows.push_back(std::move(r));}
        return saves_.preparePaged(root_.doc,root_.revision,target.head,target.tail,target.count,rows);
    }catch(const std::bad_alloc&){return Status::Memory;}catch(const std::length_error&){return Status::Memory;}
}
void PagedDocument::finish(Group& g)noexcept {
    // Placeholder is allocated before queue admission; no allocation here.
    // Discard redo while preserving the new destination at the back.
    while(history_.size()>cursor_+1){historyBytes_-=history_[history_.size()-2].charge;history_[history_.size()-2]=std::move(history_.back());history_.pop_back();}
    root_.head=g.after.head;root_.tail=g.after.tail;root_.count=g.after.count;++root_.revision;
    history_.back()=std::move(g);const auto cost=history_.back().charge;
    while(history_.size()>budget_.groups||historyBytes_>budget_.bytes-cost){historyBytes_-=history_.front().charge;history_.pop_front();}
    historyBytes_+=cost;cursor_=history_.size();
}
Status PagedDocument::commitStroke(Value value){
    if(!stroke_)return Status::Conflict;
    if(!valid(value))return Status::Invalid;
    if(!acceptsStrokeCapacity(value.ink->samples.capacity()))return Status::HistoryLimit;
    auto& g=*stroke_;auto& p=g.patches.front();p.after->value=std::move(value);p.after->content=p.after->geometry=root_.revision+1;
    g.after.head=root_.head?root_.head:p.id;g.after.tail=p.id;g.after.count=root_.count+1;
    if(!add(g.charge,charge(p.after->value),budget_.bytes)){p.after->value={};return Status::HistoryLimit;}
    const auto status=enqueue(g,true,true);
    if(status!=Status::Ok){g.charge-=charge(p.after->value);p.after->value={};return status;}
    finish(g);stroke_.reset();return Status::Ok;
}
void PagedDocument::cancelStroke()noexcept {if(stroke_){stroke_.reset();history_.pop_back();saves_.cancelStroke();}}
Status PagedDocument::history(Revision expected,bool forward,PagedSource* current){
    if(expected!=root_.revision||stroke_)return Status::Conflict;
    if(forward?cursor_==history_.size():!cursor_)return Status::Empty;
    if(root_.revision==INT64_MAX)return Status::Exhausted;
    auto& group=history_[forward?cursor_:cursor_-1];const auto& from=forward?group.before:group.after;const auto& to=forward?group.after:group.before;
    if(root_.head!=from.head||root_.tail!=from.tail||root_.count!=from.count)return Status::Invalid;
    // A style-only patch may have survived an undo/redo of an older geometry
    // edit. The original geometry revision is not necessarily current.
    const bool style=std::any_of(group.patches.begin(),group.patches.end(),[](const Patch& p){return !p.geometry;});
    if(style&&(!current||durable_!=root_.revision||saves_.size()))return Status::Conflict;
    const auto status=enqueue(group,forward,false,style?current:nullptr);if(status!=Status::Ok)return status;
    root_.head=to.head;root_.tail=to.tail;root_.count=to.count;++root_.revision;
    if(forward)++cursor_;else --cursor_;return Status::Ok;
}
bool PagedDocument::acknowledge(const std::shared_ptr<const ChangeSet>& token)noexcept {
    if(!token||token->document!=root_.doc||token->base!=durable_||!saves_.acknowledge(token))return false;
    ++durable_;return true;
}
// Selection and edit staging share the existing edit envelope. Actual
// payloads, neighbors and undo are admitted by edit() before mutation.
size_t PagedDocument::removalSelectionCredit()const noexcept {
    constexpr size_t scratchLimit=16u<<20;
    constexpr size_t perId=sizeof(Id)+sizeof(Edit)+sizeof(Patch)+2*sizeof(std::optional<Record>)+128;
    if(!budget_.groups)return 0;
    const auto room=std::min(budget_.bytes,scratchLimit);
    return room>sizeof(Group)?(room-sizeof(Group))/perId:0;
}
// Edits are staged on a bounded local working set of touched rows only.
Status PagedDocument::edit(Revision expected,std::span<const Edit> edits,PagedSource& source){
    if(expected!=root_.revision||stroke_||durable_!=root_.revision||saves_.size())return Status::Conflict;
    if(edits.empty())return Status::Ok;
    if(root_.revision==INT64_MAX)return Status::Exhausted;
    if(!budget_.groups)return Status::HistoryLimit;
    struct Slot {std::optional<Record> before,after;bool payload=false,changed=false,geometry=false;};
    // Charge conservative tree/node/patch staging separately within history
    // budget. No row is loaded just to get the absolute rank or total count.
    constexpr size_t slotCharge=sizeof(Slot)+sizeof(Patch)+128;
    constexpr size_t scratchLimit=16u<<20;
    size_t used=sizeof(Group),scratch=sizeof(Group);
    if(used>budget_.bytes||edits.size()>(budget_.bytes-used)/sizeof(Edit)||edits.size()>(scratchLimit-scratch)/sizeof(Edit))return Status::HistoryLimit;
    used+=edits.size()*sizeof(Edit);scratch+=edits.size()*sizeof(Edit);
    auto chargeSlot=[&](){return add(scratch,slotCharge,scratchLimit)&&add(used,slotCharge,budget_.bytes);};
    std::map<Id,Slot> slots;auto staged=root_;Id issued=issued_;Status failure=Status::Ok;
    auto lookup=[&](Id id,bool payload)->Slot*{
        if(!id)return nullptr;
        auto it=slots.find(id);
        if(it==slots.end()){
            if(id<=0||id>root_.ceiling||!chargeSlot()){failure=Status::HistoryLimit;return nullptr;}
            Record r{};failure=source.read(id,payload,budget_.bytes-used,r);if(failure!=Status::Ok)return nullptr;
            if(r.prev<0||r.next<0||r.prev>root_.ceiling||r.next>root_.ceiling||r.prev==id||r.next==id||
                r.geometry<=0||r.content<r.geometry||r.content>root_.revision||((r.prev==0)!=(root_.head==id))||((r.next==0)!=(root_.tail==id))||
                (payload&&!valid(r.value))||(!payload&&r.value.ink)){failure=Status::Invalid;return nullptr;}
            if(payload&&!add(used,charge(r.value),budget_.bytes)){failure=Status::HistoryLimit;return nullptr;}
            it=slots.emplace(id,Slot{r,r,payload,false,false}).first;
        }else if(payload&&!it->second.payload){
            auto& s=it->second;if(!s.before||!s.after){failure=Status::Invalid;return nullptr;}
            Record r{};failure=source.read(id,true,budget_.bytes-used,r);if(failure!=Status::Ok)return nullptr;
            if(r.prev!=s.before->prev||r.next!=s.before->next||r.content!=s.before->content||r.geometry!=s.before->geometry||!valid(r.value)) {failure=Status::Invalid;return nullptr;}
            if(!add(used,charge(r.value),budget_.bytes)){failure=Status::HistoryLimit;return nullptr;}
            s.before->value=r.value;s.after->value=std::move(r.value);s.payload=true;
        }
        if(!it->second.after){failure=Status::Invalid;return nullptr;}
        return &it->second;
    };
    auto fail=[&](){return failure==Status::Ok?Status::Invalid:failure;};
    auto neighbor=[&](Id id,bool previous,Id expectedLink)->Slot*{
        if(!id)return nullptr;
        auto* s=lookup(id,false);if(s&&(previous?s->after->next:s->after->prev)!=expectedLink){failure=Status::Invalid;return nullptr;}return s;};
    try{
        for(const auto& e:edits){
            if(e.kind==Edit::InsertAfter){
                if(!valid(e.value)||e.target<0)return Status::Invalid;
                if(issued==grantEnd_||staged.count==SIZE_MAX)return Status::Exhausted;
                auto* p=e.target?lookup(e.target,false):nullptr;if(e.target&&!p)return fail();
                const Id next=p?p->after->next:staged.head;
                auto* n=neighbor(next,false,e.target);if(next&&!n)return fail();
                if(!next&&staged.tail!=e.target)return Status::Invalid;
                if(!chargeSlot()||!add(used,charge(e.value),budget_.bytes))return Status::HistoryLimit;
                const Id id=++issued;
                if(!slots.emplace(id,Slot{{},Record{e.value,e.target,next,root_.revision+1,root_.revision+1},true,true,true}).second)return Status::Invalid;
                if(p)p->after->next=id;else staged.head=id;
                if(n)n->after->prev=id;else staged.tail=id;
                ++staged.count;
            }else{
                auto* s=lookup(e.target,true);if(!s)return fail();auto& r=*s->after;
                if(e.kind==Edit::Remove){
                    auto* p=neighbor(r.prev,true,e.target);if(r.prev&&!p)return fail();
                    auto* n=neighbor(r.next,false,e.target);if(r.next&&!n)return fail();
                    if((!r.prev&&staged.head!=e.target)||(!r.next&&staged.tail!=e.target)||!staged.count)return Status::Invalid;
                    if(p)p->after->next=r.next;else staged.head=r.next;
                    if(n)n->after->prev=r.prev;else staged.tail=r.prev;
                    s->after.reset();s->changed=s->geometry=true;--staged.count;
                }else if(e.kind==Edit::Replace){
                    if(!valid(e.value))return Status::Invalid;
                    const bool geometry=!sameGeometry(r.value,e.value);
                    if(!geometry&&r.value.rgba()==e.value.rgba())continue;
                    if(!add(used,charge(e.value),budget_.bytes))return Status::HistoryLimit;
                    r.value=e.value;s->changed=true;s->geometry|=geometry;
                }else return Status::Invalid;
            }
        }
        if(!staged.valid())return Status::Invalid;
        Group g;g.before=root_;g.after=staged;
        for(auto& [id,s]:slots)if(s.changed&&(s.before||s.after)){
            if((s.before&&!valid(s.before->value))||(s.after&&!valid(s.after->value)))return Status::Invalid;
            g.patches.push_back({id,std::move(s.before),std::move(s.after),s.geometry});}
        if(g.patches.empty()){issued_=issued;return Status::Ok;}
        // `used` conservatively includes all touched staging, even link-only
        // neighbors and intermediate replacements; never undercharge history.
        if(g.patches.capacity()>g.patches.size()){
            const auto extra=(g.patches.capacity()-g.patches.size())*sizeof(Patch);
            if(!add(used,extra,budget_.bytes)||!add(scratch,extra,scratchLimit))return Status::HistoryLimit;
        }
        g.charge=used;history_.emplace_back();
        auto status=enqueue(g,true);if(status!=Status::Ok){history_.pop_back();return status;}
        issued_=issued;finish(g);return Status::Ok;
    }catch(const std::bad_alloc&){return Status::Memory;}catch(const std::length_error&){return Status::Memory;}
}
Status PagedDocument::clear(Revision expected,PagedSource& source){
    if(expected!=root_.revision||stroke_||durable_!=root_.revision||saves_.size())return Status::Conflict;
    if(!root_.count)return Status::Ok;
    // Undoable Clear must fit before mutation. Reject large documents rather
    // than stream away their entire history or silently make Clear irreversible.
    if(root_.count>budget_.bytes/(sizeof(Edit)+sizeof(Patch)+payloadOverhead)||root_.count>(16u<<20)/sizeof(Edit))return Status::HistoryLimit;
    try {
        std::vector<Edit> edits;edits.reserve(root_.count);Id id=root_.head,prev=0;
        for(size_t i=0;i<root_.count;++i){Record r{};if(id<=0)return Status::Invalid;auto s=source.read(id,false,0,r);if(s!=Status::Ok)return s;
            if(r.prev!=prev||r.next==id||r.next<0||r.next>root_.ceiling)return Status::Invalid;
            edits.push_back({Edit::Remove,id,{}});prev=id;id=r.next;}
        if(id||prev!=root_.tail)return Status::Invalid;
        return edit(expected,edits,source);
    }catch(const std::bad_alloc&){return Status::Memory;}catch(const std::length_error&){return Status::Memory;}
}
}
