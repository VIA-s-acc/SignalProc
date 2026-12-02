#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <vector>

#include "pipeline/flatten.hpp"
#include "pipeline/migrate.hpp"
#include "pipeline/sig.hpp"

using namespace signals;
using namespace signals::pipeline;
using Catch::Matchers::ContainsSubstring;

namespace {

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

}  // namespace

TEST_CASE("mark lines round-trip with comments and text", "[marks]") {
    const std::string text = "pipeline \"m\" v2\n\n"
                             "let t_click = 1.25s\n\n"
                             "# what the speaker does\n"
                             "mark 0.42s \"начало фразы\"  # by ear\n"
                             "mark $t_click \"щелчок\"\n"
                             "mark .5s\n\n"
                             "node x = gen(kind=sine, duration=2)\n";
    const auto doc = doc_of(text);
    REQUIRE(doc.marks.size() == 3);
    CHECK(doc.marks[0].at == "0.42s");
    CHECK(doc.marks[0].text == "начало фразы");
    CHECK(doc.marks[0].comments.after == "# by ear");
    CHECK(doc.marks[0].comments.above == std::vector<std::string>{"# what the speaker does"});
    CHECK(doc.marks[1].at == "$t_click");
    CHECK(doc.marks[2].text.empty());
    const auto written = write_sig(doc);
    CHECK_THAT(written, ContainsSubstring("mark 0.42s \"начало фразы\"  # by ear"));
    CHECK_THAT(written, ContainsSubstring("mark $t_click \"щелчок\""));
    CHECK_THAT(written, ContainsSubstring("mark .5s\n"));
    CHECK(write_sig(doc_of(written)) == written);
}

TEST_CASE("a mark in samples, in v1 or inside a block is refused", "[marks]") {
    CHECK_THAT(load_error("pipeline \"m\" v2\nmark 12000 \"x\"\n"), ContainsSubstring("0.42s"));
    CHECK_THAT(load_error("pipeline \"m\" v1\nmark 1s\n"), ContainsSubstring("v2"));
    CHECK_THAT(load_error("pipeline \"m\" v2\nblock b {\n    in x\n    out y\n    mark 1s\n    x -> y\n}\n"), ContainsSubstring("mark"));
    CHECK_FALSE(load_sig("pipeline \"m\" v2\nmark 1s \"a\" \"b\"\n"));
}

TEST_CASE("mark times resolve variables and a bad one points at its line", "[marks]") {
    const auto doc = doc_of("pipeline \"m\" v2\nlet t = 1.5s\nmark 0.25s \"a\"\nmark $t \"b\"\nnode x = gen(kind=sine)\n");
    const auto marks = marks_of(doc);
    REQUIRE(marks.size() == 2);
    CHECK(marks[0].seconds == 0.25);
    CHECK(marks[0].text == "a");
    CHECK(marks[1].seconds == 1.5);
    REQUIRE(flatten(doc));
    const auto bad = flatten(doc_of("pipeline \"m\" v2\nlet n = 4000\n\nmark $n \"x\"\nnode x = gen(kind=sine)\n"));
    REQUIRE_FALSE(bad);
    CHECK(bad.error().line == 4);
    CHECK_THAT(bad.error().message, ContainsSubstring("mark"));
    CHECK_FALSE(flatten(doc_of("pipeline \"m\" v2\nmark $nope\nnode x = gen(kind=sine)\n")));
}

TEST_CASE("renaming a variable renames it in marks", "[marks]") {
    auto doc = doc_of("pipeline \"m\" v2\nlet t = 1s\nmark $t \"a\"\nnode x = gen(kind=sine)\n");
    REQUIRE(rename_variable(doc, "t", "click"));
    CHECK(doc.marks.front().at == "$click");
}

TEST_CASE("review 9: a node named mark still loads in v1 and v2", "[marks]") {
    for (const auto* version : {"v1", "v2"}) {
        INFO(version);
        const auto doc = load_sig(std::string{"pipeline \"m\" "} + version + "\nnode x = gen(kind=sine)\nnode mark = gain(db=0)\nnode y = gain(db=0)\nx -> mark\nmark.out -> y\n");
        INFO((doc ? std::string{} : doc.error().message));
        REQUIRE(doc);
        CHECK(doc->doc.marks.empty());
        CHECK(doc->doc.edges.size() == 2);
    }
    REQUIRE(load_sig("pipeline \"m\" v2\nnode x = gen(kind=sine)\nnode mark = gain(db=0)\nx -> mark\nmark -> x2\nnode x2 = gain(db=0)\n"));
}

TEST_CASE("review 9: a mark without a valid time says what is wrong", "[marks]") {
    CHECK_THAT(load_error("pipeline \"m\" v2\nmark -1s\n"), ContainsSubstring("-1s"));
    CHECK_THAT(load_error("pipeline \"m\" v2\nmark \"text\"\n"), ContainsSubstring("0.42s"));
}

TEST_CASE("review 9: the mark time syntax is shared by the parser and the editors", "[marks]") {
    CHECK(mark_time_valid("0.42s"));
    CHECK(mark_time_valid("$t_hit"));
    CHECK_FALSE(mark_time_valid("$a.5s"));
    CHECK_FALSE(mark_time_valid("12000"));
    CHECK_FALSE(mark_time_valid("$"));
}
