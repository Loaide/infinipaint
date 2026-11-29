#pragma once
#include "document/change_queue.hpp"

namespace engine::document {
// Root metadata and a bounded set of changed canonical records, never one
// resident node or geometry allocation per stored stroke. The caller opens a
// verified canonical generation first. Non-append commands run on the storage
// worker under a pinned revision, with input suspended and pending saves drained.
struct PagedRoot {
    Uuid doc{};Revision revision=0;Id head=0,tail=0,ceiling=0;size_t count=0;
    bool valid() const noexcept;
};
// For metadata-only reads, value may be empty. For payload reads the source
// must verify the canonical record and respect maxBytes before allocating.
// Only called by the storage worker, never by a live pen callback.
struct PagedSource {
    virtual Status read(Id id,bool payload,size_t maxBytes,Record& out)=0;
    virtual ~PagedSource()=default;
};
class PagedDocument {
    struct Patch {Id id=0;std::optional<Record> before,after;bool geometry=true;};
    struct Group {PagedRoot before{},after{};std::vector<Patch> patches;size_t charge=0;};
    PagedRoot root_;
    Revision durable_;
    Id issued_,grantEnd_;
    Budget budget_;
    ChangeQueue saves_;
    std::deque<Group> history_;
    size_t cursor_=0,historyBytes_=0;
    std::optional<Group> stroke_;
    // Before/after root snapshots keep exact endpoints without resident rows.
    void finish(Group& group) noexcept;
    Status enqueue(const Group& group,bool forward,bool reservation=false,PagedSource* current=nullptr);
    Status history(Revision expected,bool forward,PagedSource* current);
public:
    explicit PagedDocument(PagedRoot root,Budget budget={},size_t saveBytes=64u<<20);
    PagedDocument(const PagedDocument&)=delete;
    PagedDocument& operator=(const PagedDocument&)=delete;
    const PagedRoot& root()const noexcept{return root_;}
    Revision durable()const noexcept{return durable_;}
    size_t historyBytes()const noexcept{return historyBytes_;}
    size_t pendingBytes()const noexcept{return saves_.bytes();}
    size_t pendingCount()const noexcept{return saves_.size();}
    bool grant(Id first,Id last)noexcept;
    bool canAllocate()const noexcept{return issued_<grantEnd_;}
    Id nextId()const noexcept{return canAllocate()?issued_+1:0;}
    Id reservedStrokeId()const noexcept{return stroke_?issued_:0;}
    Status reserveStroke();
    bool acceptsStrokeCapacity(size_t sampleCapacity) noexcept;
    Status commitStroke(Value value);
    void cancelStroke() noexcept;
    // General edits have bounded, private touched-state staging. A source read
    // or any admission failure leaves root, history and pending saves unchanged.
    // An upper bound for privately collected removal IDs, based on the
    // existing touched-edit scratch and undo byte ceilings, not scene size.
    size_t removalSelectionCredit()const noexcept;
    Status edit(Revision expected,std::span<const Edit> edits,PagedSource& source);
    Status clear(Revision expected,PagedSource& source);
    // Style-only history actions require the current durable geometry ID, not
    // the historical ID retained before another geometry edit/undo/redo.
    Status undo(Revision expected,PagedSource* current=nullptr){return history(expected,false,current);}
    Status redo(Revision expected,PagedSource* current=nullptr){return history(expected,true,current);}
    std::shared_ptr<const ChangeSet> nextSave()const noexcept{return saves_.front();}
    bool acknowledge(const std::shared_ptr<const ChangeSet>& token)noexcept;
};
}
