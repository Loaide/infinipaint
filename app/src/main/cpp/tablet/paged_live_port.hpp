#pragma once
#include "document/paged_document.hpp"
#include <array>
#include <atomic>
#include <mutex>
#include <thread>
#include <limits>

namespace engine::tablet {
// Shared only by the ink lane and the sole SQLite owner. The span worker's
// long I/O mutex is deliberately NOT acquired by ink. A nonappend worker edit
// is legal only with admission suspended and no pen reservation. Do not call
// SQL or Java from the live lane. Lock order: state -> this port -> publication;
// worker: span session -> this port. No caller takes state under this port.
struct PagedLivePort {
    struct Slot {
        uint64_t token=0;
        std::unique_ptr<document::PagedDocument> owner;
        std::shared_ptr<const document::ChangeSet> saving;
        std::thread::id worker;
    };
    std::mutex mutex;
    // Two metadata/history owners permit staging a replacement before
    // discarding the current document. No second resident geometry scene.
    std::array<Slot,2> slots{};
    uint64_t serial=0,active=0;
    std::atomic<bool> paused{true};bool stroke=false;
    Slot* find(uint64_t token) noexcept {
        if(!token)return nullptr;
        for(auto& s:slots)if(s.token==token&&s.owner)return &s;
        return nullptr;
    }
    uint64_t install(std::unique_ptr<document::PagedDocument> candidate) noexcept {
        if(!candidate||serial==uint64_t(INT64_MAX))return 0;
        for(auto& s:slots)if(!s.owner){s.token=++serial;s.owner=std::move(candidate);s.worker=std::this_thread::get_id();return s.token;}
        return 0;
    }
    bool canActivate(uint64_t token) noexcept {
        auto* s=find(token);auto* old=find(active);
        return paused&&!stroke&&s&&!s->saving&&!s->owner->pendingCount()&&s->owner->root().revision==s->owner->durable()&&
            (!old||(!old->saving&&!old->owner->pendingCount()&&old->owner->root().revision==old->owner->durable()));
    }
    bool activate(uint64_t token) noexcept {if(!canActivate(token))return false;active=token;return true;}
    bool deactivate() noexcept {
        auto* s=find(active);if(!paused||stroke||(s&&(s->saving||s->owner->pendingCount()||s->owner->root().revision!=s->owner->durable())))return false;
        active=0;return true;
    }
    bool close(uint64_t token) noexcept {
        auto* s=find(token);if(!s||token==active||s->saving||s->owner->pendingCount()||s->owner->root().revision!=s->owner->durable())return false;
        *s=Slot{};return true;
    }
    bool workerEdit(uint64_t token) const noexcept {return token!=active||(paused&&!stroke);}
    document::PagedDocument* live(uint64_t token) noexcept {
        auto* s=find(token);return token==active&&s?s->owner.get():nullptr;
    }
};
inline PagedLivePort& pagedLivePort(){static PagedLivePort port;return port;}
}
