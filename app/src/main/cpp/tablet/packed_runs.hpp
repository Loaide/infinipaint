#pragma once
#include "tablet/spatial_pages.hpp"
namespace engine::tablet::spatial {
// Worker-private external merge. Runs use transaction-owned native pages,
// not a second index file. A consumed page is released only after its entire
// payload is copied into a charged cursor. The caller owns rollback on failure.
// Bounded fan-in merge; only 32 page cursors are resident simultaneously.
// Run page lists and all merge storage use the charged scratch allocator.
template<class Row,size_t Fanout,class Less> class PackedRuns {
    static constexpr size_t runPages=16,runRows=Fanout*runPages,mergeFanIn=32;
    using Rows=std::vector<Row,Alloc<Row>>;
    using Ids=std::vector<uint64_t,Alloc<uint64_t>>;
    struct Run {
        Ids pages;Rows cursor;size_t page=0,pos=0;
        explicit Run(Budget& b):pages(Alloc<uint64_t>(b)),cursor(Alloc<Row>(b)){}
    };
    Budget& budget_;Less less_;Rows pending_;std::vector<Run,Alloc<Run>> runs_;
    uint64_t count_=0;
    template<class Stop> static void check(Stop& stop){if(stop())throw Failure::Cancelled;}
    template<class Write,class Stop> void flush(Write& write,Stop& stop){
        if(pending_.empty())return;
        check(stop);std::sort(pending_.begin(),pending_.end(),less_);
        runs_.emplace_back(budget_);auto& run=runs_.back();run.pages.reserve((pending_.size()+Fanout-1)/Fanout);
        for(size_t i=0;i<pending_.size();i+=Fanout){check(stop);auto rows=std::span<const Row>(pending_).subspan(i,std::min(Fanout,pending_.size()-i));
            auto page=[&](uint64_t id){run.pages.push_back(id);};
            if constexpr(requires{write(rows,page);})write(rows,page);else page(write(rows));}
        pending_.clear();
    }
public:
    PackedRuns(Budget& b,Less less):budget_(b),less_(less),pending_(Alloc<Row>(b)),runs_(Alloc<Run>(b)){pending_.reserve(runRows);}
    uint64_t count()const noexcept{return count_;}
    template<class Write,class Stop> void add(const Row& row,Write& write,Stop& stop){
        if(count_==UINT64_MAX)throw Failure::Capacity;
        pending_.push_back(row);++count_;if(pending_.size()==runRows)flush(write,stop);
    }
    template<class Write,class Read,class Emit,class Stop> void drain(Write& write,Read& read,Emit& emit,Stop& stop){
        flush(write,stop);{Rows released{Alloc<Row>(budget_)};pending_.swap(released);}
        auto merge=[&](size_t first,size_t last,auto& sink){
            std::vector<size_t,Alloc<size_t>> heap{Alloc<size_t>(budget_)};heap.reserve(last-first);
            auto advancePage=[&](Run& run){
                check(stop);if(run.page==run.pages.size())return false;
                run.cursor.resize(Fanout);const auto n=read(run.pages[run.page++],std::span<Row>(run.cursor));
                if(!n||n>Fanout)throw Failure::Invalid;
                run.cursor.resize(n);run.pos=0;return true;
            };
            auto later=[&](size_t a,size_t b){return less_(runs_[b].cursor[runs_[b].pos],runs_[a].cursor[runs_[a].pos]);};
            for(size_t i=first;i<last;++i)if(advancePage(runs_[i]))heap.push_back(i);
            std::make_heap(heap.begin(),heap.end(),later);uint64_t emitted=0;
            while(!heap.empty()){
                check(stop);std::pop_heap(heap.begin(),heap.end(),later);auto i=heap.back();heap.pop_back();auto& run=runs_[i];
                sink(run.cursor[run.pos++]);++emitted;
                if(run.pos<run.cursor.size()||advancePage(run)){heap.push_back(i);std::push_heap(heap.begin(),heap.end(),later);}
                else {Rows empty{Alloc<Row>(budget_)};run.cursor.swap(empty);Ids ids{Alloc<uint64_t>(budget_)};run.pages.swap(ids);}
            }
            return emitted;
        };
        // Each merge consumes the old pages before emitting the replacement.
        // The caller's read port recycles them inside the same transaction.
        while(runs_.size()>mergeFanIn){
            std::vector<Run,Alloc<Run>> next{Alloc<Run>(budget_)};
            next.reserve((runs_.size()-1)/mergeFanIn+1);Rows output{Alloc<Row>(budget_)};output.reserve(Fanout);
            uint64_t merged=0;
            for(size_t first=0;first<runs_.size();first+=mergeFanIn){
                const auto last=std::min(first+mergeFanIn,runs_.size());
                if(last-first==1){next.push_back(std::move(runs_[first]));continue;}
                next.emplace_back(budget_);auto& run=next.back();
                auto flushOutput=[&]{if(output.empty())return;check(stop);auto rows=std::span<const Row>(output);
                    auto page=[&](uint64_t id){run.pages.push_back(id);};
                    if constexpr(requires{write(rows,page);})write(rows,page);else page(write(rows));
                    output.clear();};
                auto sink=[&](const Row& row){output.push_back(row);if(output.size()==Fanout)flushOutput();};
                merged+=merge(first,last,sink);flushOutput();
            }
            // A carried singleton is counted by the final merge instead.
            if(merged>count_)throw Failure::Invalid;
            runs_.swap(next);
        }
        if(merge(0,runs_.size(),emit)!=count_)throw Failure::Invalid;
    }
};
}
