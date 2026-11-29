#pragma once
#include <algorithm>
#include "document/change_queue.hpp"
#include "document/codec.hpp"
namespace engine::document {
inline bool changeHeader(const ChangedRow& row,wire::Header& out) noexcept {
    const auto& v=row.value;if(!v.ink)return false;auto brush=v.ink->brush;brush.rgba=v.rgba();return wire::header(brush,v.dx,v.dy,out);
}
inline bool changeChunk(const ChangedRow& row,int ordinal,std::vector<uint8_t>& out){
    const auto& v=row.value;if(!v.ink||ordinal<0||ordinal>=550)return false;
    const auto start=size_t(ordinal)*wire::chunkSamples;if(start>=v.ink->samples.size())return false;
    auto points=std::span(v.ink->samples).subspan(start);points=points.first(std::min(points.size(),wire::chunkSamples));
    out.resize(points.size()*wire::sampleBytes);return wire::samples(points,out);
}
}
