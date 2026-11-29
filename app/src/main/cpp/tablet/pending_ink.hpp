#pragma once
#include "document/change_queue.hpp"
#include <array>
#include <cassert>
#include <memory>
#include <algorithm>

namespace engine::tablet {
// Bounded visible append/deletion suffix. A durable save is NOT permission to
// retire ink. Only a complete GPU scene for the same activation can cover it.
// Caller serializes mutations with the live/scene publication lock. The
// snapshot consists only of immutable references, never copied vertex data.
template<class Shape> class PendingInk {
public:
    static constexpr size_t slots=document::ChangeQueue::slots;
    struct Entry {document::Id id=0;document::Revision revision=0;size_t bytes=0;std::shared_ptr<const Shape> shape;
        std::shared_ptr<const std::vector<document::Id>> deleted;bool clear=false;};
    struct Snapshot {
        document::Uuid doc{};uint64_t scene=0;
        document::Revision base=0,visible=0,barrier=0;
        size_t count=0,bytes=0;std::array<Entry,slots> rows{};
        // Only an unbroken append/deletion suffix may augment the durable
        // scene. Arbitrary order splices require a new verified base.
        bool completeFrom(document::Revision revision) const noexcept {
            if(!scene||revision<base||revision<barrier||revision>visible)return false;
            auto next=revision;
            for(size_t i=0;i<count;++i)if(rows[i].revision>revision){if(next==INT64_MAX||rows[i].revision!=++next)return false;}
            return next==visible;
        }
        // An exact-camera dense composite cannot subtract a base stroke.
        // It can, however, ignore deletions proven absent from that base,
        // remove unmerged suffix ink, or discard the whole base on Clear.
        bool clearsBase(document::Revision after)const noexcept {
            for(size_t i=count;i>0;--i){const auto& r=rows[i-1];
                if(r.clear&&r.revision>after)return completeFrom(r.revision);}
            return false;
        }
        template<class MayContain> bool denseComposable(document::Revision revision,MayContain mayContain)const noexcept {
            if(clearsBase(revision))return true;
            if(!completeFrom(revision))return false;
            for(size_t i=0;i<count;++i){const auto& r=rows[i];
                if(r.revision<=revision||!r.deleted)continue;
                for(auto id:*r.deleted){
                    bool suffix=false;
                    for(size_t j=0;j<i;++j)if(rows[j].revision>revision&&rows[j].shape&&rows[j].id==id){suffix=true;break;}
                    if(!suffix&&mayContain(id))return false;
                }
            }
            return true;
        }
        bool erased(document::Id id,document::Revision after) const noexcept {
            for(size_t i=0;i<count;++i){const auto& r=rows[i];if(r.revision<=after)continue;
                if(r.clear||(r.deleted&&std::binary_search(r.deleted->begin(),r.deleted->end(),id)))return true;}
            return false;
        }
    };
private:
    Snapshot data_{};size_t limit_=0;bool reserved_=false;
public:
    void reset(document::Uuid doc,uint64_t scene,document::Revision revision,size_t limit) noexcept {
        data_={};data_.doc=doc;data_.scene=scene;data_.base=data_.visible=data_.barrier=revision;limit_=limit;reserved_=false;
    }
    bool reserve() noexcept {if(!data_.scene||reserved_||data_.count==slots||data_.bytes>=limit_||data_.visible==INT64_MAX)return false;reserved_=true;return true;}
    void cancel() noexcept {reserved_=false;}
    size_t remaining() const noexcept {return limit_-data_.bytes;}
    bool canCommit(document::Id id,document::Revision revision,size_t bytes) const noexcept {
        if(!reserved_||id<=0||data_.visible==INT64_MAX||revision!=data_.visible+1||!bytes||bytes>remaining()||data_.count==slots)return false;
        for(size_t i=0;i<data_.count;++i)if(data_.rows[i].id==id)return false;
        return true;
    }
    void commit(document::Id id,document::Revision revision,size_t bytes,std::shared_ptr<const Shape> shape) noexcept {
        assert(shape&&canCommit(id,revision,bytes));data_.rows[data_.count++]={id,revision,bytes,std::move(shape),{},false};data_.bytes+=bytes;data_.visible=revision;reserved_=false;
    }
    // Deletion-only groups and Clear can be exactly applied to a sparse base.
    // IDs must be sorted unique; immutable payload belongs to the worker.
    bool deleteGroup(document::Revision revision,std::shared_ptr<const std::vector<document::Id>> ids,bool clear) noexcept {
        const size_t bytes=ids?ids->capacity()*sizeof(document::Id):0;
        if(reserved_||data_.visible==INT64_MAX||revision!=data_.visible+1||data_.count==slots||bytes>remaining()||
            (!clear&&(!ids||ids->empty()))||(ids&&(!std::is_sorted(ids->begin(),ids->end())||
            std::adjacent_find(ids->begin(),ids->end())!=ids->end()||(!ids->empty()&&ids->front()<=0))))return false;
        data_.rows[data_.count++]={0,revision,bytes,{},std::move(ids),clear};data_.visible=revision;data_.bytes+=bytes;return true;
    }
    // A nonappend edit is not composable with an older arbitrary sparse base.
    // Keep old content only as an explicitly held presentation, never as a
    // complete current frame. No arbitrary order guess or stale tombstone.
    bool advanceEdit(document::Revision revision) noexcept {
        if(reserved_||data_.visible==INT64_MAX||revision!=data_.visible+1)return false;
        data_.visible=data_.barrier=revision;return true;
    }
    Snapshot snapshot() const noexcept {return data_;}
    // Move out retired refs so final destruction can occur on the worker,
    // outside the publication lock. Caller supplies actual GL proof, not SQL ack.
    bool retire(document::Uuid doc,uint64_t scene,document::Revision revision,Snapshot& retired) noexcept {
        if(doc!=data_.doc||scene!=data_.scene||revision<data_.base||revision>data_.visible||retired.count)return false;
        size_t n=0;while(n<data_.count&&data_.rows[n].revision<=revision){data_.bytes-=data_.rows[n].bytes;retired.rows[n]=std::move(data_.rows[n]);++n;}
        retired.count=n;
        if(n)for(size_t i=n;i<data_.count;++i)data_.rows[i-n]=std::move(data_.rows[i]);
        for(size_t i=data_.count-n;i<data_.count;++i)data_.rows[i]={};
        data_.count-=n;data_.base=revision;return true;
    }
};
}
