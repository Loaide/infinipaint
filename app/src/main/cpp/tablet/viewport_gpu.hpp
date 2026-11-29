#pragma once
#include "tablet/viewport_exchange.hpp"
#include <GLES2/gl2.h>

namespace engine::tablet::spans {
// GL-owner state. A complete GPU scene replaces the old one only after the
// worker decoded everything, allocation succeeded and every upload slice
// completed. No GPU calls occur under the exchange lock. No raster cache.
// Context-loss and shutdown must be called explicitly by the GL owner.
class ViewportGpu {
    std::unique_ptr<PreparedViewport> pending_;
    GLuint staging_=0,active_=0;
    size_t uploaded_=0,activeBytes_=0,stagingBytes_=0;
    std::atomic<uint64_t>* charge_=nullptr;
    std::atomic<uint64_t>* otherGpu_=nullptr,*high_=nullptr;
    void add(size_t n) noexcept {
        if(charge_){auto total=charge_->fetch_add(n)+n;if(high_)spatial::peak(*high_,total+(otherGpu_?otherGpu_->load():0));}
    }
    void release(size_t n) noexcept {if(charge_)charge_->fetch_sub(n);}
    ViewportTicket activeTicket_{};
    spatial::Window activeCoverage_{};
    ViewportVector<BatchStroke> activeStrokes_;
    uint64_t context_=0;
    void discardPending(ViewportExchange& exchange,bool deleteName) noexcept {
        if(staging_&&deleteName)glDeleteBuffers(1,&staging_);
        staging_=0;uploaded_=0;release(stagingBytes_);stagingBytes_=0;exchange.retire(pending_);
    }
public:
    static constexpr size_t frameUploadBytes=1u<<20;
    enum class Progress {Idle,Pending,Committed,Obsolete,Failed,OrderedRange,OrderedCommitted};
    explicit ViewportGpu(std::atomic<uint64_t>* charge=nullptr,std::atomic<uint64_t>* otherGpu=nullptr,std::atomic<uint64_t>* high=nullptr) noexcept:charge_(charge),otherGpu_(otherGpu),high_(high){}
    ViewportGpu(const ViewportGpu&)=delete;
    ViewportGpu& operator=(const ViewportGpu&)=delete;
    void contextLost(ViewportExchange& exchange,uint64_t next) noexcept {
        // Old names belong to the old context, even if numerically reused.
        exchange.forgetPublished();discardPending(exchange,false);active_=0;
        activeTicket_={};activeCoverage_={};release(activeBytes_);activeBytes_=0;ViewportVector<BatchStroke>{}.swap(activeStrokes_);context_=next;
    }
    void close(ViewportExchange& exchange) noexcept {
        exchange.forgetPublished();discardPending(exchange,true);
        if(active_)glDeleteBuffers(1,&active_);
        active_=0;release(activeBytes_);activeBytes_=0;activeTicket_={};activeCoverage_={};ViewportVector<BatchStroke>{}.swap(activeStrokes_);context_=0;
    }
    const ViewportTicket& activeTicket() const noexcept {return activeTicket_;}
    // GL owner only. Do not expose unguarded GPU handles to a frame caller.
    // A miss performs no rendering, even for a complete empty prior scene.
    // The caller must choose a separately identified incomplete/held frame
    // policy; it must not mark this target as presented with complete ink.
    bool covers(const ViewportStamp& target) const noexcept {
        return activeTicket_.serial&&context_==target.context&&
            coversViewport(activeTicket_.stamp,activeCoverage_,target);
    }
    template<class Draw> bool drawCovered(const ViewportStamp& target,Draw&& draw) const {
        if(!covers(target))return false;
        return draw(target,active_,activeStrokes_);
    }
    size_t activeBytes() const noexcept {return activeBytes_;}
    // `budget` is capped even if a caller passes a bigger value. One advance
    // per frame; production must share its upload credit with all other lanes.
    // `lastUpload` reports bytes submitted, not physical driver allocation.
    template<class Range> Progress advance(ViewportExchange& exchange,size_t budget,size_t& lastUpload,Range&& consume) noexcept {
        lastUpload=0;
        if(!context_)return Progress::Failed;
        if(!pending_)pending_=exchange.claim();
        if(!pending_)return Progress::Idle;
        const auto t=pending_->ticket;
        auto fail=[&]{if(pending_->ordered)exchange.cancelIfCurrent(t);discardPending(exchange,true);return Progress::Failed;};
        if(t.stamp.context!=context_||!exchange.current(t)){discardPending(exchange,true);return Progress::Obsolete;}
        const auto bytes=pending_->batch.vertices.size()*sizeof(V1Vertex);
        if(bytes>reviewVertexBytes||glGetError()!=GL_NO_ERROR){return fail();}
        if(uploaded_<bytes&&!budget)return Progress::Pending;
        if(bytes&&!staging_){
            // Charge the complete candidate allocation before requesting storage.
            stagingBytes_=bytes;add(bytes);
            glGenBuffers(1,&staging_);
            if(!staging_){return fail();}
            glBindBuffer(GL_ARRAY_BUFFER,staging_);
            // Reserve once, but transfer at most the shared frame credit.
            glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(bytes),nullptr,GL_STATIC_DRAW);
            if(glGetError()!=GL_NO_ERROR){glBindBuffer(GL_ARRAY_BUFFER,0);return fail();}
        }
        if(uploaded_<bytes){
            const auto amount=std::min({bytes-uploaded_,budget,frameUploadBytes});
            if(!amount){glBindBuffer(GL_ARRAY_BUFFER,0);return Progress::Pending;}
            glBindBuffer(GL_ARRAY_BUFFER,staging_);
            auto data=reinterpret_cast<const uint8_t*>(pending_->batch.vertices.data());
            glBufferSubData(GL_ARRAY_BUFFER,GLintptr(uploaded_),GLsizeiptr(amount),data+uploaded_);
            lastUpload=amount;glBindBuffer(GL_ARRAY_BUFFER,0);
            if(glGetError()!=GL_NO_ERROR){return fail();}
            uploaded_+=amount;
        }
        if(uploaded_!=bytes)return Progress::Pending;
        if(pending_->ordered){
            const bool terminal=pending_->terminal;
            if(!consume(*pending_,staging_)){const bool current=exchange.current(t);exchange.cancelIfCurrent(t);discardPending(exchange,true);return current?Progress::Failed:Progress::Obsolete;}
            if(!exchange.current(t)||(terminal&&!exchange.commitOrdered(t,[]() noexcept {}))){discardPending(exchange,true);return Progress::Obsolete;}
            // The compositor owns only the temporary attachment, not this
            // range's geometry. Release its bounded GPU/CPU range before
            // issuing credit for the next worker slice.
            discardPending(exchange,true);return terminal?Progress::OrderedCommitted:Progress::OrderedRange;
        }
        // Empty viewport is also a complete scene. Previous GPU storage is
        // deleted only after the new full scene's metadata has been installed.
        GLuint old=0;size_t oldBytes=0;
        const bool installed=exchange.commit(t,[&]() noexcept {
            old=active_;oldBytes=activeBytes_;active_=staging_;staging_=0;stagingBytes_=0;activeTicket_=t;activeCoverage_=pending_->queried;activeBytes_=bytes;
            activeStrokes_.swap(pending_->batch.strokes); // outgoing metadata retires to worker
        });
        if(!installed){discardPending(exchange,true);return Progress::Obsolete;}
        uploaded_=0;exchange.retire(pending_);
        if(old)glDeleteBuffers(1,&old);
        release(oldBytes);
        return Progress::Committed;
    }
    Progress advance(ViewportExchange& exchange,size_t budget,size_t& lastUpload) noexcept {
        return advance(exchange,budget,lastUpload,[](const PreparedViewport&,GLuint){return false;});
    }

};
}
