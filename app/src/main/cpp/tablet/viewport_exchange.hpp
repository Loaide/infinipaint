#pragma once
// One complete worker-to-renderer handoff. No raw canonical or resident mesh
// references cross the port. Only the worker decodes and frees vertex payloads.
#include "tablet/viewport_batch.hpp"
#include <atomic>
#include <mutex>
#include <memory>
#include <limits>

namespace engine::tablet::spans {
struct ViewportStamp {
    uint64_t docHi=0,docLo=0,scene=0,camera=0,context=0;
    document::Revision revision=0;
    double x=0,y=0,zoom=1;
    int width=0,height=0;
    bool operator==(const ViewportStamp&) const = default;
    spatial::Window window() const noexcept {
        const double fx=float(x),fy=float(y),fz=float(zoom);
        return {fx,fy,fx+width/fz,fy+height/fz};
    }
    bool valid() const noexcept {
        // The v1 shader consumes float uniforms (including dimensions).
        // Reject collapsed or nonrepresentable mappings rather than certify
        // an empty world window for a positive-size framebuffer.
        if(!(docHi||docLo)||revision<0||!scene||!camera||!context||width<=0||height<=0||
           width>(1<<24)||height>(1<<24)||!std::isfinite(x)||!std::isfinite(y)||
           std::abs(x)>std::numeric_limits<float>::max()||std::abs(y)>std::numeric_limits<float>::max()||
           !(zoom>=.1&&zoom<=16))return false;
        const auto w=window();return w.valid()&&w.minX<w.maxX&&w.minY<w.maxY;
    }
};
// Spatial completeness belongs to a *query window*, not a camera epoch,
// nonempty mesh, or the mere fact that an upload completed. The exact
// revision/scene/context must match; a different camera is allowed only
// when its entire quantized window is contained. v1 packet bounds enclose
// shader expansion over the supported zoom range (see v1_span_vertices).
inline bool sameWindow(spatial::Window a,spatial::Window b) noexcept {
    return a.valid()&&b.valid()&&a.minX==b.minX&&a.minY==b.minY&&a.maxX==b.maxX&&a.maxY==b.maxY;
}
// Exactly two authorized query windows: the target itself and a conservative
// 25% margin on each side. The actual completed query is still carried through
// JNI, and a margin does not change the target's presentation mapping.
inline spatial::Window prefetchWindow(spatial::Window w) noexcept {
    const double dx=(w.maxX-w.minX)*.25,dy=(w.maxY-w.minY)*.25;
    return {w.minX-dx,w.minY-dy,w.maxX+dx,w.maxY+dy};
}
inline bool authorizedWindow(spatial::Window queried,spatial::Window target) noexcept {
    return sameWindow(queried,target)||sameWindow(queried,prefetchWindow(target));
}
inline bool coversViewport(const ViewportStamp& source,spatial::Window queried,const ViewportStamp& target) noexcept {
    return source.valid()&&target.valid()&&authorizedWindow(queried,source.window())&&
        source.docHi==target.docHi&&source.docLo==target.docLo&&source.revision==target.revision&&
        source.scene==target.scene&&source.context==target.context&&queried.contains(target.window());
}
struct ViewportTicket {
    ViewportStamp stamp{};uint64_t serial=0;
    bool operator==(const ViewportTicket&) const = default;
};
struct PreparedViewport {
    ViewportTicket ticket{};spatial::Window queried{};ViewportBatch batch{};
    bool ordered=false,terminal=false;uint64_t range=0;
};
// Fixed-slot ownership: at most one decoded candidate (building, ready,
// claimed, or retired). Obsolete ready data is freed by the worker only.
// GL must return its claim even after cancellation or context loss. Callers
// arrange another worker wakeup after retirement if newer work is pending.
class ViewportExchange {
    mutable std::mutex mutex_;
    std::atomic<uint64_t> serial_{0};
    ViewportTicket desired_{};
    std::unique_ptr<PreparedViewport> ready_,retired_;
    bool building_=false;
    ViewportTicket claimed_{},published_{};uint64_t committedSerial_=0;
    spatial::Window claimedCoverage_{},publishedCoverage_{};
    uint64_t orderedSerial_=0,nextRange_=0;bool orderedEnd_=false,claimedOrdered_=false,claimedTerminal_=false;
    ViewportTicket publishedDense_{};
    uint64_t nextSerial() noexcept {
        const auto n=serial_.load(std::memory_order_relaxed);
        // Saturate, do not reuse a serial (including on cancellation).
        if(n==std::numeric_limits<uint64_t>::max())return 0;
        serial_.store(n+1,std::memory_order_release);return n+1;
    }
    bool denseCovers(const ViewportStamp& target) const noexcept {
        const auto& s=publishedDense_.stamp;
        return publishedDense_.serial&&s.width==target.width&&s.height==target.height&&
            float(s.x)==float(target.x)&&float(s.y)==float(target.y)&&float(s.zoom)==float(target.zoom)&&
            sameWindow(s.window(),target.window())&&coversViewport(s,s.window(),target);
    }
    bool vectorCovers(const ViewportStamp& target) const noexcept {
        const auto& s=published_.stamp;
        return published_.serial&&s.width==target.width&&s.height==target.height&&coversViewport(s,publishedCoverage_,target);
    }
public:
    enum class Stage {Ready,Obsolete,Busy,Invalid};
    enum class Covered {Miss=0,Clean=1,Retired=2};
    ViewportTicket request(ViewportStamp stamp) noexcept {
        if(!stamp.valid())return {};
        std::lock_guard lock(mutex_);
        const auto n=nextSerial();desired_=n?ViewportTicket{stamp,n}:ViewportTicket{};orderedSerial_=nextRange_=0;orderedEnd_=false;return desired_;
    }
    // The coordinator requires full target containment, not a speculative
    // refresh margin. Adopt under the same lock as publication/cancellation.
    Covered adoptCovered(const ViewportStamp& target) noexcept {
        std::lock_guard lock(mutex_);
        const bool dense=denseCovers(target);
        if(!dense&&!vectorCovers(target))return Covered::Miss;
        const bool invalidated=desired_.serial&&desired_.serial!=committedSerial_;
        if(invalidated)nextSerial();
        desired_={};orderedSerial_=nextRange_=0;orderedEnd_=false;
        if(!dense)publishedDense_={};
        return invalidated?Covered::Retired:Covered::Clean;
    }
    // Legacy diagnostic: exercise the original inner-band refresh policy.
    bool reuse(ViewportStamp target) noexcept {
        std::lock_guard lock(mutex_);
        if(denseCovers(target)){nextSerial();desired_={};return true;}
        if(!vectorCovers(target))return false;
        const auto w=target.window();const double dx=(w.maxX-w.minX)*.125,dy=(w.maxY-w.minY)*.125;
        const spatial::Window guard{w.minX-dx,w.minY-dy,w.maxX+dx,w.maxY+dy};
        if(!sameWindow(w,published_.stamp.window())&&!publishedCoverage_.contains(guard))return false;
        // Vector reuse supersedes the exact-camera dense proof. The GL
        // owner may retire that attachment without racing a later reuse.
        nextSerial();desired_={};publishedDense_={};return true;
    }
    // GL invalidates proof when it loses or deletes the installed GPU base.
    // In-flight requests for the lost context cannot commit after cancel.
    void forgetPublished() noexcept {
        std::lock_guard lock(mutex_);nextSerial();desired_={};published_={};publishedCoverage_={};publishedDense_={};
    }
    void cancel() noexcept {
        std::lock_guard lock(mutex_);nextSerial();desired_={};
    }
    void cancelIfCurrent(const ViewportTicket& t) noexcept {
        std::lock_guard lock(mutex_);if(t.serial&&t==desired_){nextSerial();desired_={};}
    }
    void cancelOrdered() noexcept {
        std::lock_guard lock(mutex_);if(desired_.serial&&orderedSerial_==desired_.serial){nextSerial();desired_={};}
    }
    // Dense proof is only for the exact completed presentation, never a
    // coverage margin or permission to reproject an image during navigation.
    void forgetDense() noexcept {std::lock_guard lock(mutex_);publishedDense_={};}
    void forgetDense(const ViewportTicket& expected) noexcept {std::lock_guard lock(mutex_);if(publishedDense_==expected)publishedDense_={};}
    // A stable exact-camera attachment may keep a small unmerged append
    // suffix across canonical acknowledgements. Never defer a different
    // pending request or an incomplete candidate.
    bool denseNavigation()const noexcept {
        std::lock_guard lock(mutex_);return publishedDense_.serial||(desired_.serial&&orderedSerial_==desired_.serial);
    }
    ViewportTicket stableDense()const noexcept {
        std::lock_guard lock(mutex_);
        return publishedDense_.serial&&(!desired_.serial||desired_==publishedDense_)?publishedDense_:ViewportTicket{};
    }
    bool densePublished(const ViewportTicket& expected) const noexcept {std::lock_guard lock(mutex_);return expected.serial&&publishedDense_==expected;}
    // Retire an old dense attachment for a new candidate only while the
    // candidate remains current; a concurrent same-camera reuse wins.
    bool retireDenseFor(const ViewportTicket& candidate,const ViewportTicket& old) noexcept {
        std::lock_guard lock(mutex_);if(!candidate.serial||desired_!=candidate)return false;
        if(publishedDense_==old)publishedDense_={};
        return true;
    }
    ViewportTicket desired() const noexcept {std::lock_guard lock(mutex_);return desired_;}
    bool current(const ViewportTicket& t) const noexcept {
        // Complete stamp comparison also protects against forged/reused tickets.
        std::lock_guard lock(mutex_);return t.serial&&t==desired_;
    }
    // Worker only. Release outside the port mutex, never on the GL/UI owner.
    void collect() noexcept {
        std::unique_ptr<PreparedViewport> obsolete,retired;
        {std::lock_guard lock(mutex_);retired=std::move(retired_);
            if(ready_&&ready_->ticket!=desired_)obsolete=std::move(ready_);}
    }
    Stage available(const ViewportTicket& t) noexcept {
        collect();std::lock_guard lock(mutex_);
        if(!t.serial||t!=desired_||t.serial==committedSerial_)return Stage::Obsolete;
        return building_||claimed_.serial||ready_||retired_?Stage::Busy:Stage::Ready;
    }
    template<class Stop> Stage stage(const ViewportTicket& t,spatial::Window queried,std::span<const uint8_t> bytes,Stop& stop) noexcept {
        collect();
        {std::lock_guard lock(mutex_);
            if(!t.serial||t!=desired_||t.serial==committedSerial_)return Stage::Obsolete;
            if(!authorizedWindow(queried,t.stamp.window())||orderedSerial_==t.serial)return Stage::Invalid;
            if(building_||claimed_.serial||ready_||retired_)return Stage::Busy;
            building_=true;}
        std::unique_ptr<PreparedViewport> candidate;
        Stage result=Stage::Invalid;
        try {
            auto cancelled=[&]{return stop()||serial_.load(std::memory_order_acquire)!=t.serial;};
            // Only an assembled complete query may publish, not a cursor page.
            demand(bytes.size()>=batchHeader&&bytes.size()<=viewportWireBytes);
            Reader r{bytes.data()};demand(r.get<uint32_t>()==batchMagic);
            const auto version=r.get<uint32_t>();demand(version==2||version==3);
            candidate=std::make_unique<PreparedViewport>();candidate->ticket=t;candidate->queried=queried;
            candidate->batch=decodeViewportBatch(bytes,t.stamp.revision,queried,cancelled);
            result=cancelled()?Stage::Obsolete:Stage::Ready;
        } catch(spatial::Failure failure) {result=failure==spatial::Failure::Cancelled||!current(t)?Stage::Obsolete:Stage::Invalid;}
          catch(...) {result=!current(t)?Stage::Obsolete:Stage::Invalid;}
        {std::lock_guard lock(mutex_);building_=false;
            if(t!=desired_)result=Stage::Obsolete;
            if(result==Stage::Ready)ready_=std::move(candidate);}
        return result;
    }
    // One ordered range at a time. The worker's pinned canonical cursor is
    // the provenance authority; no UI caller can stage arbitrary range bytes.
    // A terminal empty message is an explicit, successfully validated EOF.
    template<class Stop> Stage stageOrdered(const ViewportTicket& t,spatial::Window queried,std::span<const uint8_t> bytes,
                                            uint64_t range,bool terminal,OrderedBoundary& proof,Stop& stop) noexcept {
        collect();
        {std::lock_guard lock(mutex_);
            if(!t.serial||t!=desired_||t.serial==committedSerial_)return Stage::Obsolete;
            if(!sameWindow(queried,t.stamp.window())||range==UINT64_MAX||terminal!=bytes.empty()||
               (orderedSerial_==t.serial?(orderedEnd_||range!=nextRange_):range!=0))return Stage::Invalid;
            if(building_||claimed_.serial||ready_||retired_)return Stage::Busy;
            building_=true;
        }
        std::unique_ptr<PreparedViewport> candidate;Stage result=Stage::Invalid;auto nextProof=proof;
        try{
            auto cancelled=[&]{return stop()||serial_.load(std::memory_order_acquire)!=t.serial;};
            stopped(cancelled());candidate=std::make_unique<PreparedViewport>();candidate->ticket=t;candidate->queried=queried;
            candidate->ordered=true;candidate->terminal=terminal;candidate->range=range;
            if(terminal)candidate->batch.revision=t.stamp.revision;
            else candidate->batch=decodeOrderedViewportPage(bytes,t.stamp.revision,queried,nextProof,cancelled);
            result=cancelled()?Stage::Obsolete:Stage::Ready;
        }catch(spatial::Failure failure){result=failure==spatial::Failure::Cancelled||!current(t)?Stage::Obsolete:Stage::Invalid;}
         catch(...){result=!current(t)?Stage::Obsolete:Stage::Invalid;}
        {std::lock_guard lock(mutex_);building_=false;if(t!=desired_)result=Stage::Obsolete;
            if(result==Stage::Ready){proof=nextProof;orderedSerial_=t.serial;nextRange_=range+1;orderedEnd_=terminal;ready_=std::move(candidate);}}
        return result;
    }
    // Final publication linearizes against request/cancel. Install must only
    // swap preallocated metadata/handles, never call GL or destroy payloads.
    template<class Install> bool commit(const ViewportTicket& t,Install&& install) noexcept {
        static_assert(noexcept(install()));
        std::lock_guard lock(mutex_);
        if(!t.serial||claimed_!=t||t!=desired_||t.serial==committedSerial_||claimedOrdered_)return false;
        install();committedSerial_=t.serial;published_=t;publishedCoverage_=claimedCoverage_;publishedDense_={};return true;
    }
    template<class Install> bool commitOrdered(const ViewportTicket& t,Install&& install) noexcept {
        static_assert(noexcept(install()));std::lock_guard lock(mutex_);
        if(!t.serial||claimed_!=t||t!=desired_||t.serial==committedSerial_||!claimedOrdered_||!claimedTerminal_||orderedSerial_!=t.serial||!orderedEnd_)return false;
        install();committedSerial_=t.serial;publishedDense_=t;return true;
    }
    // GL only: claim and retire use ownership transfer, never copy vertex data.
    std::unique_ptr<PreparedViewport> claim() noexcept {
        std::lock_guard lock(mutex_);
        if(claimed_.serial||!ready_||ready_->ticket!=desired_)return {};
        claimed_=ready_->ticket;claimedCoverage_=ready_->queried;claimedOrdered_=ready_->ordered;claimedTerminal_=ready_->terminal;return std::move(ready_);
    }
    void retire(std::unique_ptr<PreparedViewport>& p) noexcept {
        if(!p)return;
        std::lock_guard lock(mutex_);
        // Only a claim from this port is accepted. Never destroy on GL.
        if(claimed_!=p->ticket||retired_)return;
        retired_=std::move(p);claimed_={};claimedCoverage_={};claimedOrdered_=claimedTerminal_=false;
    }
};
inline ViewportExchange& streamedViewportExchange() {static ViewportExchange exchange;return exchange;}
}
