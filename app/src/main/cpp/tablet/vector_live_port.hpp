#pragma once
#include "tablet/live_prefix.hpp"
#include "document/document.hpp"
#include "document/change_queue.hpp"
#include "stroke/spline.hpp"
#include "tablet/view_intent.hpp"
#include <optional>

namespace engine::tablet {
// Implemented by the existing native publication owner. Pages share the
// live memory ledger and are released after the final backend reader.
struct VectorLiveCharge {
    size_t bytes;
    explicit VectorLiveCharge(size_t);
    ~VectorLiveCharge();
    VectorLiveCharge(const VectorLiveCharge&)=delete;
};
using VectorCurvePrefix=LivePrefix<stroke::CurveSpan,VectorLiveCharge,128>;
struct VectorActiveInk {
    uint64_t id=0,tailRevision=0;
    document::Brush brush{};
    VectorCurvePrefix::View stable;
    std::optional<stroke::CurveSpan> tail;
    input::RawInputPoint raw{};
    input::CleanInputPoint filtered{};
    float rawPeak=0,filteredPeak=0;
    bool hasPoint=false;
};
struct VectorPendingChange {
    document::Id id=0;
    document::Revision revision=0;
    std::shared_ptr<const document::Ink> ink;
    std::shared_ptr<const std::vector<document::Id>> deleted;
    bool clear=false;
    // Final stable prefix, last tail and endpoints of the just-sealed live
    // stroke. Same live ID enables resource adoption at lift; the canonical
    // record still supplies authoritative replay and terminal-cap semantics.
    VectorActiveInk sealed{};
};
struct VectorLiveFrame {
    document::Uuid doc{};uint64_t scene=0,sequence=0;
    document::Revision base=0,visible=0,barrier=0;
    VectorActiveInk active;
    size_t count=0;
    std::array<VectorPendingChange,document::ChangeQueue::slots> changes{};
    // A consumer may only apply an unbroken suffix to an earlier verified
    // base. A nonappend edit requires a new complete ordered scene.
    bool completeFrom(document::Revision revision)const noexcept{
        if(!scene||revision<base||revision<barrier||revision>visible)return false;
        auto next=revision;
        for(size_t i=0;i<count;++i)if(changes[i].revision>revision){if(next==INT64_MAX||changes[i].revision!=++next)return false;}
        return next==visible;
    }
    bool erased(document::Id id,document::Revision after)const noexcept{
        for(size_t i=0;i<count;++i){const auto& c=changes[i];if(c.revision<=after)continue;
            if(c.clear||(c.deleted&&std::binary_search(c.deleted->begin(),c.deleted->end(),id)))return true;}
        return false;
    }
};
// Nonblocking snapshot, no GL/Vulkan calls, no input or document lock.
// Active curve pages and immutable pending Ink remain valid while retained.
// Diagnostic/reference observation only. Production uses the single-reader
// combined lease below, which also supplies retirement authority.
std::optional<VectorLiveFrame> tryVectorLiveFrame();

// Receipt from a source-complete VectorScenePort.Sink.seal, tied to the
// backend resource generation. Window describes the actual queried coverage.
// A backend may partition the base into independently owned resources; it
// must pin a complete ordered view for the lifetime of the frame lease.
struct VectorBaseStamp {
    document::Uuid doc{};
    uint64_t scene=0,generation=0,serial=0;
    document::Revision revision=0;
    double left=0,top=0,right=0,bottom=0;
    bool covers(const ViewIntent&) const noexcept;
};
// An actual immutable base owner, not a naked camera stamp. Backend derives
// from this type to pin its sealed resources. Any asynchronous device use
// must retain its own resource lease until the corresponding device fence.
struct VectorBaseResource {
    const VectorBaseStamp stamp;
    explicit VectorBaseResource(VectorBaseStamp value) noexcept:stamp(value){}
    virtual ~VectorBaseResource()=default;
    VectorBaseResource(const VectorBaseResource&)=delete;
};
class VectorFrameLease {
    friend std::optional<VectorFrameLease> tryVectorFrame(std::shared_ptr<const VectorBaseResource>);
    uint64_t ticket_=0;
    std::shared_ptr<const VectorBaseResource> base_;
    ViewIntent view_{};
    VectorLiveFrame live_{};
    bool acknowledged_=false;
    VectorFrameLease(uint64_t ticket,std::shared_ptr<const VectorBaseResource> base,ViewIntent view,VectorLiveFrame live) noexcept;
public:
    VectorFrameLease(const VectorFrameLease&)=delete;
    VectorFrameLease& operator=(const VectorFrameLease&)=delete;
    VectorFrameLease(VectorFrameLease&&) noexcept;
    VectorFrameLease& operator=(VectorFrameLease&&)=delete;
    ~VectorFrameLease();
    const VectorBaseStamp& base() const noexcept{return base_->stamp;}
    const VectorBaseResource& resource() const noexcept{return *base_;}
    const ViewIntent& view() const noexcept{return view_;}
    const VectorLiveFrame& live() const noexcept{return live_;}
    bool baseErased(document::Id id)const noexcept{return live_.erased(id,base().revision);}
    bool appendVisible(size_t i)const noexcept{
        if(i>=live_.count)return false;
        const auto& c=live_.changes[i];return c.ink&&c.revision>base().revision&&!live_.erased(c.id,c.revision);
    }
    // Base groups have revision base().revision. Apply ONLY later changes in
    // order, including tombstones/Clear; draw active ink last. Call only
    // after actual complete backend presentation, never on SQL/upload ack.
    // Retirement advances to the BASE revision, not the overlay revision.
    bool acknowledgePresented() noexcept;
};
// Select before paged activation with input suspended. The existing GLES
// diagnostic app never selects this mode. No GPU API in these operations.
bool selectVectorConsumer(bool enabled) noexcept;
uint64_t vectorConsumerGeneration() noexcept;
bool invalidateVectorConsumer() noexcept; // resource loss; old leases cannot ack
bool updateVectorViewport(int width,int height) noexcept;
std::optional<VectorFrameLease> tryVectorFrame(std::shared_ptr<const VectorBaseResource>);
}
