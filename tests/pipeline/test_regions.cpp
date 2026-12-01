#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/metrics.hpp"
#include "i18n/i18n.hpp"
#include "pipeline/block.hpp"
#include "pipeline/cache.hpp"
#include "pipeline/executor.hpp"
#include "pipeline/flatten.hpp"
#include "pipeline/graph.hpp"
#include "pipeline/migrate.hpp"
#include "pipeline/region.hpp"
#include "pipeline/sig.hpp"
#include "support/cli_run.hpp"
#include "support/golden.hpp"
#include "support/paths.hpp"

using namespace signals;
using namespace signals::pipeline;
using Catch::Matchers::ContainsSubstring;

namespace {

struct Ran {
    std::vector<Value> out;
    std::vector<std::string> notes;
};

core::Result<Ran> attempt(std::string_view type, std::vector<Value> inputs, const Params& params = {}) {
    const auto* t = find_block_type(type);
    REQUIRE(t);
    auto resolved = resolve_params(*t, params);
    INFO(type << ": " << (resolved ? std::string{} : resolved.error().message));
    REQUIRE(resolved);
    Ran r;
    RunContext ctx{std::filesystem::temp_directory_path()};
    ctx.notes = &r.notes;
    auto out = t->run(ctx, inputs, *resolved);
    if (!out) return std::unexpected{out.error()};
    r.out = std::move(*out);
    return r;
}

Ran run(std::string_view type, std::vector<Value> inputs, const Params& params = {}) {
    auto r = attempt(type, std::move(inputs), params);
    INFO(type << ": " << (r ? std::string{} : r.error().message));
    REQUIRE(r);
    return *r;
}

const core::AudioBuffer& audio(const Value& v) { return std::get<core::AudioBuffer>(v); }
core::AudioBuffer buffer(double rate, std::vector<std::vector<double>> channels) { return {rate, std::move(channels)}; }
std::vector<double> ramp(std::size_t n, double scale = 1) {
    std::vector<double> v(n);
    for (std::size_t k = 0; k < n; ++k) v[k] = scale * static_cast<double>(k + 1);
    return v;
}

PipelineDoc doc_of(std::string_view text) {
    auto loaded = load_sig(text);
    INFO((loaded ? std::string{} : loaded.error().message));
    REQUIRE(loaded);
    return loaded->doc;
}

std::string load_error(std::string_view text) {
    const auto loaded = load_sig(text);
    REQUIRE_FALSE(loaded);
    return loaded.error().message;
}

const nlohmann::json& golden() {
    static const auto g = signals::test::load_golden("regions.json");
    return g;
}

std::vector<std::vector<double>> matrix(const nlohmann::json& j) { return j.get<std::vector<std::vector<double>>>(); }

double worst(const core::AudioBuffer& a, const std::vector<std::vector<double>>& b) {
    REQUIRE(a.channels.size() == b.size());
    double w = 0;
    for (std::size_t c = 0; c < b.size(); ++c) {
        REQUIRE(a.channels[c].size() == b[c].size());
        w = std::max(w, core::max_abs_error(a.channels[c], b[c]));
    }
    return w;
}

}  // namespace

TEST_CASE("a region lists ascending intervals in seconds or samples", "[regions]") {
    const auto seconds = parse_region("0.42s..1.10s, 1.60s..2.35s");
    REQUIRE(seconds);
    REQUIRE(seconds->size() == 2);
    CHECK((*seconds)[0].seconds);
    CHECK((*seconds)[0].from == 0.42);
    CHECK((*seconds)[1].to == 2.35);
    const auto samples = parse_region("12000..12480");
    REQUIRE(samples);
    CHECK_FALSE(samples->front().seconds);
    CHECK(samples->front().from == 12000);
    CHECK(parse_region("0s..1s,1s..2s"));
    CHECK(parse_region("  3..9 ,  12..30  "));
}

TEST_CASE("a bad region says what is wrong", "[regions]") {
    for (const auto* text : {"", "1s", "abc", "1s..0.5s", "1s..1s", "0s..1s, 0.5s..2s", "0s..100", "0s..1s, 100..200", "-1..4", "1.5..4", "2s..x"}) {
        INFO(text);
        const auto r = parse_region(text);
        REQUIRE_FALSE(r);
        CHECK_FALSE(r.error().message.empty());
    }
    CHECK_THAT(parse_region("0s..1s, 0.5s..2s").error().message, ContainsSubstring("0.5s..2s"));
}

TEST_CASE("region spans round seconds by the rate and clip to the signal", "[regions]") {
    const auto r = parse_region("0.05s..0.12s, 0.35s..0.5s, 0.6s..0.7s");
    REQUIRE(r);
    std::size_t outside = 0;
    const auto spans = region_spans(*r, 100, 40, &outside);
    REQUIRE(spans.size() == 2);
    CHECK(spans[0].begin == 5);
    CHECK(spans[0].end == 12);
    CHECK(spans[1].begin == 35);
    CHECK(spans[1].end == 40);
    CHECK(outside == 1);
}

TEST_CASE("region lines round-trip with comments and are v2 only", "[regions]") {
    const std::string text = "pipeline \"r\" v2\n\n"
                             "# speech parts\n"
                             "region speech = 0.42s..1.10s, 1.60s..2.35s  # by ear\n"
                             "let lv = 3\n"
                             "region click = \"12000..12480\"\n\n"
                             "node x = gen(kind=sine, duration=3)\n"
                             "node a = take(region=$speech)\n\n"
                             "x -> a\n";
    const auto doc = doc_of(text);
    REQUIRE(doc.lets.size() == 3);
    CHECK(doc.lets[0].region);
    CHECK(doc.lets[0].value == "0.42s..1.10s, 1.60s..2.35s");
    CHECK(doc.lets[0].comments.after == "# by ear");
    CHECK_FALSE(doc.lets[1].region);
    CHECK(doc.lets[2].value == "12000..12480");
    const auto written = write_sig(doc);
    CHECK_THAT(written, ContainsSubstring("region speech = 0.42s..1.10s, 1.60s..2.35s  # by ear"));
    CHECK_THAT(written, ContainsSubstring("region click = 12000..12480"));
    CHECK(write_sig(doc_of(written)) == written);
    CHECK_THAT(load_error("pipeline \"r\" v1\nregion s = 0s..1s\n"), ContainsSubstring("v2"));
    CHECK_THAT(load_error("pipeline \"r\" v2\nblock b {\n    in x\n    out y\n    region s = 0s..1s\n    x -> y\n}\n"), ContainsSubstring("region"));
    CHECK_THAT(load_error("pipeline \"r\" v2\nlet s = 1\nregion s = 0s..1s\n"), ContainsSubstring("s"));
}

TEST_CASE("a region feeds take through a variable and a bad one points at its line", "[regions]") {
    const auto flat = flatten(doc_of("pipeline \"r\" v2\nlet t = 0.5s\nregion speech = 0s..$t, 1s..2s\n"
                                     "node x = gen(kind=sine, duration=3)\nnode a = take(region=$speech)\nx -> a\n"));
    REQUIRE(flat);
    CHECK(flat->nodes.at(1).params.at("region") == "0s..0.5s, 1s..2s");
    CHECK(flat->nodes.at(1).source.at("region") == "$speech");
    const auto bad = flatten(doc_of("pipeline \"r\" v2\n\nregion speech = 1s..0s\nnode x = gen(kind=sine)\n"));
    REQUIRE_FALSE(bad);
    CHECK(bad.error().line == 3);
    CHECK_THAT(bad.error().message, ContainsSubstring("speech"));
    const auto quoted = flatten(doc_of("pipeline \"r\" v2\nnode x = gen(kind=sine, duration=3)\nnode a = take(region=\"0.5s..1.2s, 2s..3s\")\nx -> a\n"));
    REQUIRE(quoted);
}

TEST_CASE("a block sees a document region only through a parameter", "[regions]") {
    const std::string body = "block clean(part=0s..1s) {\n    in x\n    out y\n    node t = take(region=$part)\n    x -> t -> y\n}\n"
                             "node x = gen(kind=sine, duration=3)\n";
    const auto passed = flatten(doc_of("pipeline \"r\" v2\nregion speech = 1s..2s\n" + body + "node c = clean(part=$speech)\nx -> c\n"));
    REQUIRE(passed);
    CHECK(std::ranges::find(passed->nodes, std::string{"c/t"}, &NodeDecl::id)->params.at("region") == "1s..2s");
    const auto hidden = flatten(doc_of("pipeline \"r\" v2\nregion speech = 1s..2s\n" +
                                       std::string{"block peek {\n    in x\n    out y\n    node t = take(region=$speech)\n    x -> t -> y\n}\n"} +
                                       "node x = gen(kind=sine)\nnode c = peek()\nx -> c\n"));
    REQUIRE_FALSE(hidden);
    CHECK_THAT(hidden.error().message, ContainsSubstring("speech"));
}

TEST_CASE("set changes a region like a variable", "[regions]") {
    auto doc = doc_of("pipeline \"r\" v2\nregion speech = 0s..1s\nnode x = gen(kind=sine, duration=3)\nnode a = take(region=$speech)\nx -> a\n");
    REQUIRE(apply_set(doc, "speech=1s..2s"));
    CHECK(doc.lets.front().value == "1s..2s");
    CHECK(doc.lets.front().region);
    CHECK_FALSE(apply_set(doc, "speech=2s..1s"));
}

TEST_CASE("take keeps the region and joins its pieces", "[regions][blocks]") {
    const auto in = buffer(10, {ramp(10), ramp(10, -1)});
    const auto r = run("take", {in}, {{"region", "1..3, 5..6, 8..20"}});
    CHECK(audio(r.out[0]).channels == std::vector<std::vector<double>>{{2, 3, 6, 9, 10}, {-2, -3, -6, -9, -10}});
    CHECK(audio(r.out[0]).sample_rate == 10);
    CHECK(r.notes.empty());
    const auto seconds = run("take", {buffer(10, {ramp(10)})}, {{"region", "0.1s..0.3s"}});
    CHECK(audio(seconds.out[0]).channels.front() == std::vector<double>{2, 3});
}

TEST_CASE("take on an empty, one-sample or outside signal gives an empty output and a note", "[regions][blocks]") {
    const auto empty = run("take", {buffer(8, {{}})}, {{"region", "0..4"}});
    CHECK(audio(empty.out[0]).channels == std::vector<std::vector<double>>{{}});
    const auto one = run("take", {buffer(8, {{5}})}, {{"region", "0..4"}});
    CHECK(audio(one.out[0]).channels.front() == std::vector<double>{5});
    const auto outside = run("take", {buffer(10, {ramp(10)})}, {{"region", "5s..6s"}});
    CHECK(audio(outside.out[0]).channels == std::vector<std::vector<double>>{{}});
    REQUIRE(outside.notes.size() == 1);
    CHECK_THAT(outside.notes.front(), ContainsSubstring("5s..6s"));
}

TEST_CASE("splice switches to the part inside the region with a raised cosine edge", "[regions][blocks]") {
    const auto base = buffer(10, {std::vector<double>(10, 0.0)});
    const auto part = buffer(10, {std::vector<double>(10, 1.0)});
    const auto hard = run("splice", {base, part}, {{"region", "2..5"}, {"fade", "0"}});
    CHECK(audio(hard.out[0]).channels.front() == std::vector<double>{0, 0, 1, 1, 1, 0, 0, 0, 0, 0});
    const auto soft = audio(run("splice", {base, part}, {{"region", "2..8"}, {"fade", "2"}}).out[0]).channels.front();
    CHECK(soft[1] == 0);
    CHECK(soft[2] == 0);
    CHECK(std::abs(soft[3] - 0.5) < 1e-15);
    CHECK(soft[4] == 1);
    CHECK(soft[5] == 1);
    CHECK(std::abs(soft[6] - 0.5) < 1e-15);
    CHECK(soft[7] == 0);
    CHECK(soft[8] == 0);
    const auto stereo = run("splice", {buffer(10, {ramp(10), ramp(10)}), buffer(10, {ramp(10, -1), ramp(10, -1)})}, {{"region", "0..10"}, {"fade", "0"}});
    CHECK(audio(stereo.out[0]).channels == std::vector<std::vector<double>>{ramp(10, -1), ramp(10, -1)});
}

TEST_CASE("splice refuses parts that do not match and notes a region past the end", "[regions][blocks]") {
    CHECK_FALSE(attempt("splice", {buffer(10, {ramp(10)}), buffer(10, {ramp(9)})}, {{"region", "0..4"}}));
    CHECK_FALSE(attempt("splice", {buffer(10, {ramp(10)}), buffer(10, {ramp(10), ramp(10)})}, {{"region", "0..4"}}));
    CHECK_FALSE(attempt("splice", {buffer(10, {ramp(10)}), buffer(20, {ramp(10)})}, {{"region", "0..4"}}));
    const auto empty = run("splice", {buffer(8, {{}}), buffer(8, {{}})}, {{"region", "0..4"}});
    CHECK(audio(empty.out[0]).channels == std::vector<std::vector<double>>{{}});
    const auto past = run("splice", {buffer(10, {ramp(10)}), buffer(10, {ramp(10, 2)})}, {{"region", "8..12, 20..30"}, {"fade", "0"}});
    CHECK(audio(past.out[0]).channels.front() == std::vector<double>{1, 2, 3, 4, 5, 6, 7, 8, 18, 20});
    REQUIRE(past.notes.size() == 1);
    CHECK_THAT(past.notes.front(), ContainsSubstring("20..30"));
}

TEST_CASE("take and splice match the numpy formulas", "[regions][blocks][golden]") {
    const auto& g = golden();
    const auto fs = g["fs"].get<double>();
    const auto x = buffer(fs, matrix(g["x"]));
    const auto part = buffer(fs, matrix(g["part"]));
    for (const auto& c : g["cases"]) {
        const auto region = c["region"].get<std::string>();
        INFO(region);
        CHECK(worst(audio(run("take", {x}, {{"region", region}}).out[0]), matrix(c["take"])) == 0);
        const auto spliced = run("splice", {x, part}, {{"region", region}, {"fade", c["fade"].get<std::string>()}});
        CHECK(worst(audio(spliced.out[0]), matrix(c["splice"])) < 1e-12);
    }
}

TEST_CASE("a note from a block reaches the node status", "[regions][executor]") {
    const auto doc = doc_of("pipeline \"r\" v2\nnode x = gen(kind=sine, duration=1)\nnode a = take(region=5s..6s)\nx -> a\nprobe a\n");
    const auto graph = build_graph(doc, std::filesystem::temp_directory_path());
    REQUIRE(graph);
    ResultCache cache{0};
    core::CancelToken cancel;
    const auto r = run_graph(*graph, cache, {}, cancel);
    REQUIRE(r);
    const auto it = std::ranges::find(r->nodes, std::string{"a"}, &NodeStatus::id);
    REQUIRE(it != r->nodes.end());
    CHECK(it->state == NodeState::done);
    CHECK_THAT(it->message, ContainsSubstring("5s..6s"));
}

TEST_CASE("signals run prints a block note after the node table", "[regions][cli]") {
    const auto dir = signals::test::temp_path("regions-cli");
    std::filesystem::create_directories(dir);
    const auto sig = dir / "outside.sig";
    std::ofstream{sig} << "pipeline \"r\" v2\nregion late = 5s..6s\nnode x = gen(kind=sine, duration=1)\nnode a = take(region=$late)\nx -> a\nprobe a\n";
    const auto [code, out, err] = signals::test::run_cli({"signals", "run", sig.string()});
    INFO(err);
    REQUIRE(code == 0);
    const auto table = out.find("take");
    const auto note = out.find("5s..6s");
    REQUIRE(table != std::string::npos);
    REQUIRE(note != std::string::npos);
    CHECK(table < note);
    const auto [jcode, json, jerr] = signals::test::run_cli({"signals", "run", sig.string(), "--json"});
    REQUIRE(jcode == 0);
    CHECK_THAT(json, ContainsSubstring("5s..6s"));
}

TEST_CASE("review 8: a cached node keeps its note", "[regions][executor]") {
    const auto doc = doc_of("pipeline \"r\" v2\nnode x = gen(kind=sine, duration=1)\nnode a = take(region=5s..6s)\nx -> a\nprobe a\n");
    const auto graph = build_graph(doc, std::filesystem::temp_directory_path());
    REQUIRE(graph);
    ResultCache cache{std::size_t{1} << 26};
    core::CancelToken cancel;
    REQUIRE(run_graph(*graph, cache, {}, cancel));
    const auto again = run_graph(*graph, cache, {}, cancel);
    REQUIRE(again);
    const auto it = std::ranges::find(again->nodes, std::string{"a"}, &NodeStatus::id);
    REQUIRE(it != again->nodes.end());
    CHECK(it->state == NodeState::cached);
    CHECK_THAT(it->message, ContainsSubstring("5s..6s"));
}

TEST_CASE("review 8: bounds are plain decimal numbers on every platform", "[regions]") {
    for (const auto* text : {"0x1p-3s..0x1p-2s", "0s..1e308s", "0s..infs", "0s..nans", "0s..1.5e+9s", "0s..+1s"}) {
        INFO(text);
        CHECK_FALSE(parse_region(text));
    }
    CHECK(parse_region("0s..1e2s"));
    CHECK(parse_region("0.5s..1.25s"));
}

TEST_CASE("review 8: a region error names the region line", "[regions]") {
    const auto bad = flatten(doc_of("pipeline \"r\" v2\nregion r = $nope..1s\nnode x = gen(kind=sine)\n"));
    REQUIRE_FALSE(bad);
    CHECK_THAT(bad.error().message, ContainsSubstring("region r"));
}
