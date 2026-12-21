#pragma once
#include "engine/mechanics/GpuPolaris.h"
#include "spatium_gpu45_common.h"

namespace aiverse::lib::mechanics::polaris::test {

template<class S> void run(gfx::Device& d) {
    using namespace spatial::test45;
    constexpr uint32_t count = 4099;
    constexpr bool exact = compute::kGpuRealDeterministic<S>;
    constexpr double tolerance = 0.000002; // normalized per pair by max(1 N, lower force limit)
    GpuPolaris<S> gpu;
    require(gpu.initialize(d), "initialize POLARIS", d);
    std::vector<uint32_t> words;
    std::vector<BasicVec3<S>> refs;
    std::vector<double> limits;
    Rng rng(421);
    for (uint32_t i = 0; i < count; ++i) {
        const auto radius = S::fromRatio(rng.range(1,10000000),1000);
        const auto limit = S::fromInt(rng.range(1,1000000));
        BasicMagnet<S> a{static_cast<Pole>(int(i % 3)-1), S::fromRatio(rng.range(0,100),100), radius, limit};
        BasicMagnet<S> b{static_cast<Pole>(int(i / 3 % 3)-1), S::fromInt(1), radius, limit};
        auto offset = [&]() { return radius * S::fromRatio(rng.range(-1024,1024),1024); };
        BasicVec3<S> delta{offset(),offset(),offset()};
        if (i % 37 == 0) delta = {};
        if (i % 41 == 0) delta = {radius,{},{}};
        if (i % 43 == 0) a.radiusM = {};
        if (i % 47 == 0) {
            a.radiusM = b.radiusM = S::fromInt(5);
            delta = {S::fromInt(3),S::fromInt(4),{}};
        }
        gpu.appendPair(words, a, b, delta);
        refs.push_back(force(a,b,delta));
        limits.push_back(limit.toDouble());
    }
    Buffers buffers(d);
    const auto input = buffers.upload(words);
    const size_t size = count * 3 * compute::kGpuRealWords<S>;
    const auto output = buffers.make(size * sizeof(uint32_t));
    submit(d, [&] {
        return !gpu.dispatch(d, 0, input, output) && !gpu.dispatch(d, count, input, input)
            && !gpu.dispatch(d, count, output, input) && gpu.dispatch(d, count, input, output);
    });
    const auto data = buffers.read<uint32_t>(output,size);
    gpu.shutdown(d);
    double maxError = 0;
    for (size_t i = 0; i < count; ++i) {
        auto compare = [&](size_t axis, S expected) {
            S actual = compute::gpuRealRead(data.data(), i*3+axis, S{});
            const double error = std::abs(expected.toDouble() - actual.toDouble()) / limits[i];
            require(exact ? actual == expected : error <= tolerance, "POLARIS force mismatch", d);
            maxError = std::max(maxError, error);
        };
        compare(0,refs[i].x);
        compare(1,refs[i].y);
        compare(2,refs[i].z);
    }
    std::cout << "POLARIS " << (exact ? "fixed" : "float") << " pairs " << count
              << " max normalized error " << maxError << '\n';
}
} // namespace aiverse::lib::mechanics::polaris::test
