#pragma once
#include <algorithm>
#include <array>
#include <numeric>
#ifdef _MSC_VER
#include <execution>
#endif

namespace kysppc
{
// The portable path (including WebAssembly) has no thread-pool dependency.
template<class F>
void rasterBands(int extent, int minimum, const F& process)
{
#ifdef _MSC_VER
    constexpr int limit = 64;
    const int count = std::clamp(extent / minimum, 1, limit);
    if (count > 1)
    {
        std::array<int,limit> indices;
        std::iota(indices.begin(),indices.begin()+count,0);
        std::for_each(std::execution::par,indices.begin(),indices.begin()+count,[&](int i) {
            process(i*extent/count,(i+1)*extent/count);
        });
        return;
    }
#endif
    process(0,extent);
}
}
