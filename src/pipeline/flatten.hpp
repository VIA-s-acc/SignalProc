#pragma once

#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "pipeline/block.hpp"
#include "pipeline/region.hpp"
#include "pipeline/sig.hpp"

namespace signals::pipeline {

struct Scope {
    std::map<std::string, std::string, std::less<>> values;
    std::map<std::string, std::filesystem::path, std::less<>> origins = {};
};

struct FlattenOptions {
    bool calls = true;
    bool partial = false;
};

struct NamedRegion {
    std::string name;
    std::vector<Interval> intervals;
};

struct MarkTime {
    double seconds = 0;
    std::string text;
    int line = 0;
};

struct LetValue {
    std::string name, text;
    std::optional<double> number;
    std::string expanded;
};

std::expected<Scope, SigError> resolve_lets(std::span<const LetDecl> lets);
core::Result<std::string> substitute(std::string_view value, const Scope& scope, ParamSpec::Kind kind);
std::vector<std::string> variables_in(std::string_view value);
std::vector<LetValue> let_values(std::span<const LetDecl> lets);
std::vector<NamedRegion> regions_of(const PipelineDoc& doc);
core::Result<double> mark_seconds(std::string_view at, const Scope& scope);
std::vector<MarkTime> marks_of(const PipelineDoc& doc);
std::string rename_variable_in(std::string_view text, std::string_view from, std::string_view to);
std::expected<PipelineDoc, SigError> flatten(const PipelineDoc& doc, const FlattenOptions& options = {});
std::vector<BlockType> own_block_types(const PipelineDoc& doc);

}  // namespace signals::pipeline
