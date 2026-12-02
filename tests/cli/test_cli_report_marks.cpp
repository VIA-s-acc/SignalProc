#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "support/cli_run.hpp"
#include "support/paths.hpp"

using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace {

std::string read(const fs::path& p) {
    std::ifstream in{p, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

}  // namespace

TEST_CASE("run --report draws marks and regions on the time plots only", "[cli][marks]") {
    const auto dir = signals::test::temp_path("report-marks");
    fs::remove_all(dir);
    fs::create_directories(dir);
    const auto sig = dir / "marks.sig";
    std::ofstream{sig} << "pipeline \"marks\" v2\n"
                          "region speech = 0.1s..0.3s\n"
                          "mark 0.2s \"onset & <hit>\"\n"
                          "mark 9s \"late\"\n"
                          "node x = gen(kind=sine, freq=50, rate=1000, duration=0.5)\n"
                          "probe x as \"x\"\n";
    const auto report = dir / "out" / "report.md";
    const auto [code, out, err] = signals::test::run_cli({"signals", "run", sig.string(), "--report", report.string()});
    INFO(err);
    REQUIRE(code == 0);
    const auto folder = report.parent_path() / "report_files";
    const auto time = read(folder / "x_time.svg");
    CHECK_THAT(time, ContainsSubstring("onset &amp; &lt;hit&gt;"));
    CHECK_THAT(time, ContainsSubstring("speech"));
    CHECK_THAT(time, !ContainsSubstring("late"));
    CHECK_THAT(read(folder / "x_time.csv"), !ContainsSubstring("onset"));
    CHECK_THAT(read(folder / "x_spectrum.svg"), !ContainsSubstring("onset"));
}
