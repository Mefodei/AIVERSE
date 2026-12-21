#pragma once
#include "engine/mechanics/GpuUmbra.h"
#include "spatium_gpu45_common.h"

namespace aiverse::lib::mechanics::umbra::test {

template<class S> void run(gfx::Device& d) {
    using namespace spatial::test45;
    constexpr uint32_t count = 4099;
    constexpr bool exact = compute::kGpuRealDeterministic<S>;
    GpuUmbra<S> gpu;
    require(gpu.initialize(d), "initialize UMBRA", d);
    std::vector<uint32_t> words;
    std::vector<std::optional<BasicContour<S>>> refs;
    Rng rng(421);
    require(!gpu.append(words, {}) && words.empty(), "reject malformed projection", d);
    for (uint32_t i = 0; i < count; ++i) {
        BasicProjection<S> p;
        auto coord = [&] { return S::fromRatio(rng.range(-120000,120000),1000); };
        p.source = {coord(), S::fromInt(100), coord()};
        p.receiverY = S::fromInt(-60);
        for (auto& vertex : p.caster)
            vertex = {coord(), S::fromRatio(rng.range(-60000,90000),1000), coord()};
        if (i % 5 == 0) p.caster[1].y = S::fromInt(90);
        if (i % 19 == 0) p.caster[0] = p.caster[2];
        require(gpu.append(words,p), "append primitive", d);
        refs.push_back(project(p));
    }
    Buffers buffers(d);
    const auto input = buffers.upload(words);
    const size_t size = count * 6 * compute::kGpuRealWords<S>;
    const auto output = buffers.make(size * sizeof(uint32_t));
    submit(d, [&] {
        return !gpu.dispatch(d, 0, input, output) && !gpu.dispatch(d, count, input, input)
            && !gpu.dispatch(d, count, output, input) && gpu.dispatch(d, count, input, output);
    });
    const auto data = buffers.read<uint32_t>(output,size);
    std::vector<uint32_t> supportWords;
    std::vector<std::optional<BasicVec2<S>>> contacts;
    for (uint32_t i = 0; i < 521; ++i) {
        BasicSupport<S> s;
        const auto n = [](int v){return S::fromInt(v);};
        s.before = {{{n(0),n(0)},{n(8),n(0)},{n(0),n(8)}}};
        s.after = {{{n(1),n(-1)},{n(9+i%3),n(-1)},{n(1),n(7)}}};
        s.foot = {S::fromRatio(rng.range(0,32),4),S::fromRatio(rng.range(0,32),4)};
        s.halfWidth = S::fromRatio(1,4);
        if (i%2) {
            std::swap(s.before[1],s.before[2]);
            std::swap(s.after[1],s.after[2]);
        }
        require(gpu.appendSupport(supportWords,s),"support packet",d);
        contacts.push_back(carry(s));
    }
    const auto src = buffers.upload(supportWords);
    const size_t resultSize = contacts.size()*3*compute::kGpuRealWords<S>;
    const auto dst = buffers.make(resultSize*sizeof(uint32_t));
    submit(d,[&]{return gpu.dispatchSupport(d,uint32_t(contacts.size()),src,dst);});
    const auto results = buffers.read<uint32_t>(dst,resultSize);
    size_t accepted = 0;
    for (size_t j=0; j<contacts.size(); ++j) {
        const auto read = [&](size_t axis){return compute::gpuRealRead(results.data(),j*3+axis,S{});};
        require(read(2) == S::fromInt(contacts[j] ? 1 : 0),"support admission",d);
        if (!contacts[j]) continue;
        ++accepted;
        const BasicVec2<S> got{read(0),read(1)};
        const auto delta = got-*contacts[j];
        require(exact ? got == *contacts[j] : delta.lengthSq().toDouble() <= 0.000001,"support delta",d);
    }
    require(accepted > 0 && accepted < contacts.size(),"support coverage",d);
    std::cout << "UMBRA supports " << accepted << " of " << contacts.size() << '\n';
    gpu.shutdown(d);
    double maxError = 0;
    for (size_t i = 0; i < count; ++i) {
        BasicContour<S> contour{};
        for (size_t j = 0; j < 3; ++j) {
            contour[j].x = compute::gpuRealRead(data.data(), i*6+j*2, S{});
            contour[j].y = compute::gpuRealRead(data.data(), i*6+j*2+1, S{});
        }
        const auto actual = checkedContour(contour);
        require(bool(actual) == bool(refs[i]), "UMBRA contour validity", d);
        if (!actual) continue;
        auto compare = [&](S a, S b) {
            const double error = std::abs(a.toDouble() - b.toDouble());
            require(exact ? a == b : error <= 0.0015, "UMBRA projected point mismatch", d);
            maxError = std::max(maxError, error);
        };
        for (size_t j = 0; j < 3; ++j) {
            compare(contour[j].x,(*refs[i])[j].x);
            compare(contour[j].y,(*refs[i])[j].y);
        }
    }
    std::cout << "UMBRA " << (exact ? "fixed" : "float") << " triangles " << count
              << " max error in metres " << maxError << '\n';
}
} // namespace aiverse::lib::mechanics::umbra::test
