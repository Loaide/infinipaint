#pragma once
#include "tablet/span_store.hpp"
// Transport of canonical replay packets, independent of GPU vertex expansion.
// A request selects groups; completeness and residency are consumer obligations.
namespace engine::tablet::spans::vectorScene {
constexpr uint32_t planMagic=0x4c505649, dataMagic=0x44505649, version=1;
constexpr size_t header=40, group=160, transferBytes=4ull<<20;
constexpr size_t maxGroups=(transferBytes-header)/group;
struct Header {uint32_t groups=0,packets=0;};
inline void writeHeader(Writer& w,uint32_t magic,Header h,document::Revision revision,const document::Uuid& doc){
    w.put(magic);w.put(version);w.put(h.groups);w.put(h.packets);w.put(revision);w.put(doc);
}
inline Header readPlan(std::span<const uint8_t> bytes,document::Revision revision,const document::Uuid& doc){
    demand(bytes.size()>=header&&bytes.size()<=transferBytes);Reader r{bytes.data()};
    demand(r.get<uint32_t>()==planMagic&&r.get<uint32_t>()==version);Header h{r.get<uint32_t>(),r.get<uint32_t>()};
    demand(h.groups<=maxGroups&&h.packets>=h.groups&&h.packets<=uint64_t(h.groups)*64&&r.get<int64_t>()==revision&&r.bytes<16>()==doc&&bytes.size()==header+size_t(h.groups)*group);
    return h;
}
}
