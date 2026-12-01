#include <cmath>
#include <numbers>

#include "pipeline/blocks_common.hpp"
#include "pipeline/region.hpp"

namespace signals::pipeline {

using namespace blocks;

namespace {

const ParamSpec kRegion{"region", Kind::region, "0s..1s"};

double edge(std::size_t k, std::size_t fade) {
    if (fade == 0 || k >= fade) return 1.0;
    return 0.5 - 0.5 * std::cos(std::numbers::pi * static_cast<double>(k) / static_cast<double>(fade));
}

Out take_region(const RunContext& ctx, std::span<const Value> in, const Params& p) {
    const auto& a = audio(in);
    const auto region = parse_region(param_text(p, "region"));
    if (!region) return std::unexpected{region.error()};
    core::AudioBuffer out;
    out.sample_rate = a.sample_rate;
    for (const auto& c : a.channels) {
        Samples y;
        for (const auto& s : region_spans(*region, a.sample_rate, c.size()))
            y.insert(y.end(), c.begin() + static_cast<std::ptrdiff_t>(s.begin), c.begin() + static_cast<std::ptrdiff_t>(s.end));
        out.channels.push_back(std::move(y));
    }
    note(ctx, outside_note(*region, a.sample_rate, a.frames()));
    return one(std::move(out));
}

Out splice_region(const RunContext& ctx, std::span<const Value> in, const Params& p) {
    const auto& base = audio(in, 0);
    const auto& part = audio(in, 1);
    if (auto e = same_rate("splice", base, part)) return std::unexpected{*e};
    if (base.channels.size() != part.channels.size())
        return fail(tr("pipeline.error.splice_channels"), fmt::arg("base", base.channels.size()), fmt::arg("part", part.channels.size()));
    for (std::size_t ch = 0; ch < base.channels.size(); ++ch)
        if (base.channels[ch].size() != part.channels[ch].size())
            return fail(tr("pipeline.error.splice_length"), fmt::arg("base", base.channels[ch].size()), fmt::arg("part", part.channels[ch].size()));
    const auto region = parse_region(param_text(p, "region"));
    if (!region) return std::unexpected{region.error()};
    const auto fade = param_samples(p, "fade", base.sample_rate);
    if (!fade) return std::unexpected{fade.error()};
    core::AudioBuffer out = base;
    for (std::size_t ch = 0; ch < out.channels.size(); ++ch) {
        auto& y = out.channels[ch];
        const auto& x = base.channels[ch];
        const auto& z = part.channels[ch];
        for (const auto& s : region_spans(*region, base.sample_rate, y.size()))
            for (auto i = s.begin; i < s.end; ++i) {
                const double w = std::min(edge(i - s.begin, *fade), edge(s.end - 1 - i, *fade));
                y[i] = x[i] * (1 - w) + z[i] * w;
            }
    }
    note(ctx, outside_note(*region, base.sample_rate, base.frames()));
    return one(std::move(out));
}

}  // namespace

void register_region_blocks(std::vector<BlockType>& out) {
    out.push_back({"take", kIn, kOut, {kRegion}, take_region});
    out.push_back({"splice", {{"base", PortType::signal}, {"part", PortType::signal}}, kOut, {kRegion, {"fade", Kind::samples, "0.005s"}}, splice_region});
}

}  // namespace signals::pipeline
