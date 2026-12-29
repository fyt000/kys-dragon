#pragma once
#include <algorithm>
#include <array>
#include <numeric>
#ifdef _MSC_VER
#include <execution>
#include <thread>
#endif

namespace kysppc
{
// A background lighting pass can overlap several smaller foreground jobs.
// Leave workers available for the traveller, input and the streaming upload.
class BackgroundRaster
{
public:
    BackgroundRaster() { active=true; }
    ~BackgroundRaster() { active=false; }
    static int limit()
    {
#ifdef _MSC_VER
        static const int share=std::clamp(int(std::thread::hardware_concurrency()/2),1,16);
        if (active) return share;
#endif
        return 64;
    }
private:
    static inline thread_local bool active=false;
};

// The portable path (including WebAssembly) has no thread-pool dependency.
template<class F>
void rasterBands(int extent, int minimum, const F& process)
{
#ifdef _MSC_VER
    constexpr int limit = 64;
    const int count = std::clamp(extent / minimum, 1, BackgroundRaster::limit());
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
