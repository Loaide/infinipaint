#pragma once
#include "tablet/spatial_pages.hpp"
namespace engine::tablet::spatial::generation_wire {
// Manifest is explicit LE; native Page payload is tied to the v1 little-endian
// page layout. New native ABI, recipe or schema must use a new format.
inline constexpr uint32_t magic=0x47445049,version=4;
inline constexpr size_t bytes=192;
using Wire=std::array<uint8_t,bytes>;
static_assert(std::endian::native==std::endian::little);
inline Wire encode(const GenerationState& s){
    if(!s.valid(maxIndexBytes))throw Failure::Invalid;
    Wire out{};size_t pos=0;
    auto integer=[&](uint64_t v,size_t n){for(size_t i=0;i<n;++i){out[pos++]=uint8_t(v);v>>=8;}};
    auto data=[&](const auto& a){std::copy(a.begin(),a.end(),out.begin()+pos);pos+=a.size();};
    integer(magic,4);integer(version,4);data(s.identity.document);integer(uint64_t(s.identity.revision),8);data(s.identity.source);integer(s.identity.recipe,4);
    for(uint64_t v:{s.pages,s.freeHead,s.spatialRoot,s.sequenceRoot,s.locatorRoot,s.count,uint64_t(s.tail),s.sequencePages,s.locatorPages,s.freePages,s.spanGroups})integer(v,8);
    integer(s.indexKind,4);
    assert(pos==bytes-32);document::SourceDigest hash;hash.update(std::span(out).first(pos));data(hash.finish());return out;
}
inline GenerationState decode(std::span<const uint8_t> in){
    if(in.size()!=bytes)throw Failure::Invalid;
    document::SourceDigest hash;hash.update(in.first(bytes-32));const auto digest=hash.finish();if(!std::equal(digest.begin(),digest.end(),in.end()-32))throw Failure::Invalid;
    size_t pos=0;auto integer=[&](size_t n){uint64_t v=0;for(size_t i=0;i<n;++i)v|=uint64_t(in[pos++])<<(i*8);return v;};
    auto data=[&](auto& a){std::copy_n(in.begin()+pos,a.size(),a.begin());pos+=a.size();};
    if(integer(4)!=magic||integer(4)!=version)throw Failure::Invalid;
    GenerationState s{};data(s.identity.document);s.identity.revision=std::bit_cast<int64_t>(integer(8));data(s.identity.source);s.identity.recipe=uint32_t(integer(4));
    s.pages=integer(8);s.freeHead=integer(8);s.spatialRoot=integer(8);s.sequenceRoot=integer(8);s.locatorRoot=integer(8);s.count=integer(8);s.tail=std::bit_cast<Key>(integer(8));s.sequencePages=integer(8);s.locatorPages=integer(8);s.freePages=integer(8);s.spanGroups=integer(8);s.indexKind=uint32_t(integer(4));
    if(pos!=bytes-32||!s.valid(maxIndexBytes))throw Failure::Invalid;
    return s;
}
}
