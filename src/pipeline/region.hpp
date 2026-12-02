#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"

namespace signals::pipeline {

struct Interval {
    double from = 0, to = 0;
    bool seconds = false;
    std::string text = {};
};

struct Span {
    std::size_t begin = 0, end = 0;
};

std::optional<double> parse_seconds(std::string_view text);
core::Result<std::vector<Interval>> parse_region(std::string_view text);
std::vector<Span> region_spans(std::span<const Interval> region, double rate, std::size_t frames, std::size_t* outside = nullptr);
std::string outside_note(std::span<const Interval> region, double rate, std::size_t frames);

}  // namespace signals::pipeline
