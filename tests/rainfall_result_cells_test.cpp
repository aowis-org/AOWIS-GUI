#include "drainage/rainfall_result_cells.h"
#include <cstdio>
using namespace Rainfall;
static std::array<char,8> encode(std::int64_t n) {
    std::array<char,8> bytes{};
    auto bits=std::bit_cast<std::uint64_t>(n);
    for (int i=0;i<8;++i) bytes[i]=char(bits>>(8*i));
    return bytes;
}
int main() {
    const DepthGeometry g{5,4,8,51,.01,.01};
    if (!cellAt(g,8.005,50.995) || cellAt(g,8.005,50.995)->x!=0 ||
        cellAt(g,8.005,50.995)->y!=0 || cellAt(g,g.east(),51) ||
        cellAt(g,8,g.south()) || cellAt(g,7.99,51)) return 1;
    const Cell from{2,2};
    for (std::size_t n=0;n<D8Offsets.size();++n) {
        const auto d=D8Offsets[n];
        auto payload=encode((from.y+d.y)*g.columns+from.x+d.x);
        if (direction(g,from,payload.data())!=n+1) return 2;
    }
    if (direction(g,from,encode(-1).data())!=0 ||
        direction(g,from,encode(-2).data()) ||
        direction(g,from,encode(12).data()) ||
        direction(g,from,encode(0).data()) ||
        direction(g,from,encode(20).data())) return 3;
    // A row-boundary wrap is not a D8 neighbour.
    if (direction(g,{4,0},encode(5).data())) return 4;
    const DepthGeometry large{100000,100000,1,1,.000001,.000001};
    const Cell last{99998,99999};
    if (direction(large,last,encode(9999999999LL).data())!=3) return 5;
    const double sample=123.456789;
    const auto bits=std::bit_cast<std::int64_t>(sample);
    if (scalarSample(encode(bits).data(),8)!=sample ||
        scalarSample(encode(std::bit_cast<std::int64_t>(-1.0)).data(),8) ||
        scalarSample(encode(bits).data(),3)) return 6;
    const auto negative_float=encode(std::bit_cast<std::uint32_t>(-12.5f));
    if (scalarSample(negative_float.data(),4) ||
        scalarSample(negative_float.data(),4,true)!=-12.5 ||
        scalarSample(encode(std::bit_cast<std::int64_t>(-1.0)).data(),8,true)!=-1.0 ||
        sampleBytes(RasterMetric::OriginalElevation)!=4 ||
        sampleBytes(RasterMetric::ConditionedElevation)!=4) return 7;
    std::puts("Rainfall cell picking, signed D8 links and scalar inspection passed.");
}
