#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "pipeline/block.hpp"

namespace signals::pipeline {

inline constexpr int kSigVersion = 2;

struct Comments {
    bool gap = false;
    std::vector<std::string> above = {};
    std::string after = {};
    bool empty() const { return !gap && above.empty() && after.empty(); }
};

struct NodeDecl {
    std::string id, type;
    Params params;
    int line = 0;
    bool bypass = false;
    Comments comments = {};
    Params source = {};
    std::string instance = {};
    std::string block = {};
    int def_line = 0;
};

struct LetDecl {
    std::string name, value;
    int line = 0;
    Comments comments = {};
    bool region = false;
};

struct MarkDecl {
    std::string at, text;
    int line = 0;
    Comments comments = {};
};

struct PortRef {
    std::string node, port;
    int line = 0, column = 0;
};

struct Edge {
    PortRef from, to;
    Comments comments = {};
};

struct ProbeDecl {
    PortRef at;
    std::string name;
    Comments comments = {};
};

struct PortDecl {
    std::string name;
    bool optional = false;
    int line = 0;
    Comments comments = {};
};

struct BlockDef {
    std::string name;
    Params defaults;
    std::vector<std::string> order = {};
    std::vector<PortDecl> ins = {}, outs = {};
    std::vector<LetDecl> lets = {};
    std::vector<NodeDecl> nodes = {};
    std::vector<Edge> edges = {};
    std::vector<ProbeDecl> probes = {};
    int line = 0;
    Comments comments = {};
    Comments closing = {};
    std::filesystem::path origin = {};
};

struct UseDecl {
    std::string path;
    int line = 0;
    Comments comments = {};
};

struct PipelineDoc {
    std::string name;
    int version = kSigVersion;
    std::vector<LetDecl> lets;
    std::vector<MarkDecl> marks = {};
    std::vector<NodeDecl> nodes;
    std::vector<Edge> edges;
    std::vector<ProbeDecl> probes;
    std::vector<BlockDef> blocks = {};
    std::vector<UseDecl> uses = {};
    std::vector<BlockDef> imported = {};
    std::vector<std::string> preamble = {};
    std::string header_comment = {};
    Comments tail = {};
};

struct SigError {
    int line = 0, column = 0;
    std::string message;
};

std::expected<PipelineDoc, SigError> parse_sig(std::string_view text);
std::string unescape_dollars(std::string_view value);
std::string escape_dollars(std::string_view value);
std::string write_sig(const PipelineDoc& doc);
std::string block_text(const BlockDef& block, const PipelineDoc& doc);
const BlockDef* find_own_block(const PipelineDoc& doc, std::string_view name);
void remove_edges(PipelineDoc& doc, const std::function<bool(const Edge&)>& gone);
void remove_node(PipelineDoc& doc, std::string_view id);
core::Result<void> apply_set(PipelineDoc& doc, std::string_view assignment);
core::Result<void> rename_variable(PipelineDoc& doc, std::string_view from, std::string_view to);
bool mark_time_valid(std::string_view at);
std::optional<std::string> nearest_name(std::string_view name, const std::vector<std::string>& candidates);

}  // namespace signals::pipeline
