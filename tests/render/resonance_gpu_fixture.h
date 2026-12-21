#pragma once
#include "engine/mechanics/GpuResonance.h"
#include "spatium_gpu45_common.h"

namespace aiverse::lib::mechanics::resonance::test {

template<class S> void run(gfx::Device& d) {
    using namespace spatial::test45;
    constexpr uint32_t count = 4099;
    constexpr bool exact = compute::kGpuRealDeterministic<S>;
    GpuResonance<S> gpu;
    require(gpu.initialize(d), "initialize RESONANCE", d);
    std::vector<uint32_t> words;
    std::vector<S> refs;
    Rng rng(421);
    require(!gpu.appendSample(words, {}, {}, S::fromInt(2)) && words.empty(), "reject malformed sample", d);
    for (uint32_t i = 0; i < count; ++i) {
        BasicResonator<S> body{S::fromInt(rng.range(1,20000)), S::fromInt(rng.range(1,20000)),
                               S::fromRatio(rng.range(1,1000),1000), S::fromRatio(1,2)};
        BasicDrive<S> drive{S::fromInt(rng.range(1,20000)), S::fromRatio(rng.range(0,100),100)};
        if (i % 3 == 0) drive.frequencyHz = body.naturalHz;
        if (i % 5 == 0) drive = {};
        if (i % 7 == 0) body.halfWidthHz = S::fromInt(1);
        if (i % 11 == 0) body.damping = S::fromRatio(1,65536);
        const auto prior = S::fromRatio(rng.range(0,1000),1000);
        require(gpu.appendSample(words,drive,body,prior), "append sample", d);
        refs.push_back(advance(drive,body,prior).level);
    }
    Buffers buffers(d);
    const auto input = buffers.upload(words);
    const size_t size = count * compute::kGpuRealWords<S>;
    const auto output = buffers.make(size * sizeof(uint32_t));
    submit(d, [&] {
        return !gpu.dispatch(d, 0, input, output) && !gpu.dispatch(d, count, input, input)
            && !gpu.dispatch(d, count, output, input) && gpu.dispatch(d, count, input, output);
    });
    const auto data = buffers.read<uint32_t>(output,size);
    std::vector<uint32_t> links;
    std::vector<S> expected;
    for (uint32_t j=0; j<count; ++j) {
        BasicLink<S> link{S::fromRatio(rng.range(0,100),100),S::fromRatio(rng.range(0,100),100),
                          S::fromRatio(rng.range(0,100),100),uint32_t(rng.range(1,64))};
        if (j%53 == 0) link.children = 65535;
        require(gpu.appendLink(links,link),"RESONANCE link packet",d);
        expected.push_back(transmit(link));
    }
    const auto src = buffers.upload(links);
    submit(d,[&]{return gpu.dispatchLinks(d,count,src,output);});
    const auto delivered = buffers.read<uint32_t>(output,size);
    gpu.shutdown(d);
    double maxLinkError = 0;
    for (size_t j=0; j<count; ++j) {
        const auto actual = compute::gpuRealRead(delivered.data(),j,S{});
        const auto error = std::abs(actual.toDouble() - expected[j].toDouble());
        require(exact ? actual == expected[j] : error <= 0.000002,"RESONANCE transmission mismatch",d);
        maxLinkError = std::max(maxLinkError,error);
    }
    std::cout << "RESONANCE link transfers " << count << " max error " << maxLinkError << '\n';
    double maxError = 0;
    for (size_t i = 0; i < count; ++i) {
        const S actual = compute::gpuRealRead(data.data(), i, S{});
        const double error = std::abs(refs[i].toDouble() - actual.toDouble());
        require(exact ? actual == refs[i] : error <= 0.000002, "RESONANCE level mismatch", d);
        maxError = std::max(maxError, error);
    }
    std::cout << "RESONANCE " << (exact ? "fixed" : "float") << " samples " << count
              << " max error " << maxError << '\n';
}
} // namespace aiverse::lib::mechanics::resonance::test
