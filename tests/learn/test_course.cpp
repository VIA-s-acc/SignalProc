#include <catch2/catch_test_macros.hpp>
#include <algorithm>

#include <filesystem>
#include <fstream>
#include <string>

#include "learn/lint.hpp"
#include "learn/task.hpp"
#include "support/paths.hpp"

using namespace signals::learn;

namespace {

std::string joined(const std::vector<LintIssue>& issues) {
    std::string out;
    for (const auto& i : issues) out += i.task + ": " + i.message + "\n";
    return out;
}

}  // namespace

TEST_CASE("every built-in task is solvable, not pre-solved and not cheatable", "[learn][course]") {
    const auto& course = builtin_course();
    REQUIRE(course.size() > 0);
    const std::vector<int> variants{1, 2, 3};
    const auto issues = lint_course(course, variants);
    INFO(joined(issues));
    CHECK(issues.empty());
}

TEST_CASE("lint finds a pre-solved start, a passing cheat and a bad section", "[learn][course]") {
    auto files = read_course_dir(signals::test::learn_fixture("mini"));
    REQUIRE(files.has_value());
    CHECK(lint_course(*load_course(*files), std::vector<int>{1}).empty());
    auto& start = files->at("01-basics/02-double/start.sig");
    start = files->at("01-basics/02-double/solution.sig");
    files->at("01-basics/02-double/cheats/hardcoded.sig") = start;
    auto& toml = files->at("01-basics/01-sum/task.toml");
    toml.replace(toml.find("lti-convolution"), 15, "no-such-section");
    files->at("02-more/01-delayed/ru.md") += "\nСм. {#nowhere}.\n";
    auto& title = files->at("02-more/02-bank/en.md");
    title.replace(title.find("# Bank"), 6, "# Bank {{x}}");
    auto course = load_course(*files);
    REQUIRE(course.has_value());
    const auto text = joined(lint_course(*course, std::vector<int>{1}));
    CHECK(text.find("1.2") != std::string::npos);
    CHECK(text.find("hardcoded.sig") != std::string::npos);
    CHECK(text.find("no-such-section") != std::string::npos);
    CHECK(text.find("nowhere") != std::string::npos);
    CHECK(text.find("2.2") != std::string::npos);
}

TEST_CASE("a course id comes from the real folder name, not from . or ..", "[learn][course]") {
    const Course c;
    const auto mini = signals::test::learn_fixture("mini");
    CHECK(course_id(c, mini / ".") == "mini");
    CHECK(course_id(c, mini / "01-basics" / "..") == "mini");
    CHECK(course_id(c, mini / "") == "mini");
    const auto here = std::filesystem::current_path();
    std::filesystem::current_path(mini);
    const auto dot = course_id(c, "."), up = course_id(c, std::filesystem::path{"01-basics"} / "..");
    std::filesystem::current_path(mini / "01-basics");
    const auto parent = course_id(c, "..");
    std::filesystem::current_path(here);
    CHECK(dot == "mini");
    CHECK(up == "mini");
    CHECK(parent == "mini");
}

TEST_CASE("a course can carry its book inside its own folder", "[learn][course]") {
    const auto dir = signals::test::temp_path("course-with-inner-book");
    std::filesystem::remove_all(dir);
    std::filesystem::copy(signals::test::learn_fixture("booked"), dir, std::filesystem::copy_options::recursive);
    std::filesystem::copy(std::filesystem::path{SIGNALS_SOURCE_DIR} / "tests" / "fixtures" / "books" / "mini", dir / "book",
                          std::filesystem::copy_options::recursive);
    std::ofstream{dir / "course.toml"} << "id = \"booked\"\ntitle = \"Курс\"\nbooks = [\"book\"]\n";
    auto files = read_course_dir(dir);
    REQUIRE(files);
    auto course = load_course(*files);
    INFO((course ? std::string{} : course.error().message));
    REQUIRE(course);
    CHECK(course->size() == 1);
    CHECK(course_book_dirs(*course, dir).front() == (dir / "book").lexically_normal());
}

TEST_CASE("lint names the file and line of a broken section link", "[learn][course][review]") {
    auto files = read_course_dir(signals::test::learn_fixture("mini"));
    REQUIRE(files.has_value());
    auto& toml = files->at("01-basics/01-sum/task.toml");
    toml.replace(toml.find("lti-convolution"), 15, "no-such-section");
    const auto toml_line = 1 + std::count(toml.begin(), toml.begin() + static_cast<std::ptrdiff_t>(toml.find("no-such-section")), '\n');
    auto& md = files->at("02-more/01-delayed/ru.md");
    md += "\nСм. {#nowhere}.\n";
    const auto md_line = 1 + std::count(md.begin(), md.begin() + static_cast<std::ptrdiff_t>(md.find("{#nowhere}")), '\n');
    auto course = load_course(*files);
    REQUIRE(course.has_value());
    const auto issues = lint_course(*course, std::vector<int>{1}, &*files);
    const auto where = [&](std::string_view id) {
        const auto it = std::ranges::find_if(issues, [&](const LintIssue& i) { return i.message.find(id) != std::string::npos; });
        return it == issues.end() ? std::string{} : it->where;
    };
    CHECK(where("no-such-section") == "01-basics/01-sum/task.toml:" + std::to_string(toml_line));
    CHECK(where("nowhere") == "02-more/01-delayed/ru.md:" + std::to_string(md_line));
}
