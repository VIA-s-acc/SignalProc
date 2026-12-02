#include "pipeline/region.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>

#include <fmt/format.h>

#include "i18n/i18n.hpp"
#include "pipeline/block.hpp"

namespace signals::pipeline {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

template <class... A>
core::Error fault(std::string_view key, A&&... args) {
    return {core::Errc::invalid_argument, fmt::format(fmt::runtime(tr(key)), std::forward<A>(args)...)};
}

bool bound(std::string_view text, double& value, bool& seconds) {
    seconds = text.ends_with('s');
    if (seconds) {
        const auto v = parse_seconds(text);
        if (v) value = *v;
        return v.has_value();
    }
    long long n = 0;
    const auto r = std::from_chars(text.data(), text.data() + text.size(), n);
    if (r.ec != std::errc{} || r.ptr != text.data() + text.size() || n < 0 || static_cast<double>(n) > kMaxSamples) return false;
    value = static_cast<double>(n);
    return true;
}

std::size_t to_samples(double v, bool seconds, double rate) {
    if (!seconds) return static_cast<std::size_t>(v);
    const double n = v * rate;
    return n >= kMaxSamples ? static_cast<std::size_t>(kMaxSamples) : static_cast<std::size_t>(std::llround(n));
}

}  // namespace

std::optional<double> parse_seconds(std::string_view text) {
    if (!text.ends_with('s')) return std::nullopt;
    text.remove_suffix(1);
    if (text.empty() || (!std::isdigit(static_cast<unsigned char>(text.front())) && text.front() != '.')) return std::nullopt;
    const auto mantissa = text.substr(0, text.find_first_of("eE"));
    if (!std::ranges::all_of(mantissa, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) || c == '.'; })) return std::nullopt;
    if (mantissa.size() < text.size()) {
        auto exponent = text.substr(mantissa.size() + 1);
        if (!exponent.empty() && (exponent.front() == '-' || exponent.front() == '+')) exponent.remove_prefix(1);
        if (exponent.empty() || !std::ranges::all_of(exponent, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) return std::nullopt;
    }
    double value = 0;
    std::istringstream in{std::string{text}};
    in.imbue(std::locale::classic());
    in >> value;
    if (in.fail() || in.peek() != std::char_traits<char>::eof() || !std::isfinite(value) || value < 0 || value > kMaxSamples) return std::nullopt;
    return value;
}

core::Result<std::vector<Interval>> parse_region(std::string_view text) {
    std::vector<Interval> out;
    if (trim(text).empty()) return std::unexpected{fault("pipeline.region.empty")};
    for (std::size_t at = 0; at <= text.size();) {
        const auto comma = std::min(text.find(',', at), text.size());
        const auto item = trim(text.substr(at, comma - at));
        at = comma + 1;
        const auto dots = item.find("..");
        if (dots == std::string_view::npos) return std::unexpected{fault("pipeline.region.bad_interval", fmt::arg("interval", item))};
        Interval iv;
        iv.text = std::string{item};
        bool from_seconds = false, to_seconds = false;
        const auto from_text = trim(item.substr(0, dots)), to_text = trim(item.substr(dots + 2));
        if (!bound(from_text, iv.from, from_seconds))
            return std::unexpected{fault("pipeline.region.bad_bound", fmt::arg("bound", from_text), fmt::arg("interval", item))};
        if (!bound(to_text, iv.to, to_seconds)) return std::unexpected{fault("pipeline.region.bad_bound", fmt::arg("bound", to_text), fmt::arg("interval", item))};
        if (from_seconds != to_seconds) return std::unexpected{fault("pipeline.region.mixed", fmt::arg("interval", item))};
        iv.seconds = from_seconds;
        if (!(iv.from < iv.to)) return std::unexpected{fault("pipeline.region.order", fmt::arg("interval", item))};
        if (!out.empty()) {
            const auto& prev = out.back();
            if (prev.seconds != iv.seconds)
                return std::unexpected{fault("pipeline.region.units", fmt::arg("interval", item), fmt::arg("first", out.front().text))};
            if (iv.from < prev.to) return std::unexpected{fault("pipeline.region.overlap", fmt::arg("interval", item), fmt::arg("previous", prev.text))};
        }
        out.push_back(std::move(iv));
    }
    return out;
}

std::vector<Span> region_spans(std::span<const Interval> region, double rate, std::size_t frames, std::size_t* outside) {
    std::vector<Span> out;
    if (outside) *outside = 0;
    for (const auto& iv : region) {
        const auto begin = to_samples(iv.from, iv.seconds, rate), end = std::min(to_samples(iv.to, iv.seconds, rate), frames);
        if (begin >= frames) {
            if (outside) ++*outside;
            continue;
        }
        if (begin < end) out.push_back({begin, end});
    }
    return out;
}

std::string outside_note(std::span<const Interval> region, double rate, std::size_t frames) {
    std::string list;
    for (const auto& iv : region)
        if (to_samples(iv.from, iv.seconds, rate) >= frames) list += (list.empty() ? "" : ", ") + iv.text;
    if (list.empty()) return {};
    return fmt::format(fmt::runtime(tr("pipeline.region.outside")), fmt::arg("intervals", list), fmt::arg("length", frames),
                       fmt::arg("seconds", rate > 0 ? static_cast<double>(frames) / rate : 0.0));
}

}  // namespace signals::pipeline
