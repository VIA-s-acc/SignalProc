#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "commands/cli.hpp"
#include "theory/books.hpp"
#include "theory/sections.hpp"
#include "support/paths.hpp"

namespace {

struct Ran {
    int code;
    std::string out, err;
};

Ran run(std::vector<std::string> args) {
    args.insert(args.begin(), "signals");
    std::vector<std::string_view> views(args.begin(), args.end());
    std::ostringstream out, err;
    const int code = signals::cli::run_cli(views, out, err);
    return {code, out.str(), err.str()};
}

std::string book_dir() { return (std::filesystem::path{SIGNALS_SOURCE_DIR} / "tests" / "fixtures" / "books" / "mini").string(); }

std::string course_dir() { return signals::test::learn_fixture("booked").string(); }

}  // namespace

TEST_CASE("book lint passes the sample book and fails a broken copy with file and line", "[cli][book]") {
    const auto ok = run({"book", "lint", book_dir()});
    INFO(ok.out << ok.err);
    CHECK(ok.code == 0);
    CHECK(ok.out.find("mini") != std::string::npos);
    const auto broken = signals::test::temp_path("cli-book-broken");
    std::filesystem::remove_all(broken);
    std::filesystem::copy(book_dir(), broken, std::filesystem::copy_options::recursive);
    std::ofstream{broken / "ru.md", std::ios::app} << "\nСм. {#nope}.\n";
    const auto bad = run({"book", "lint", broken.string()});
    CHECK(bad.code == 1);
    CHECK(bad.out.find("ru.md:5:") != std::string::npos);
    CHECK(bad.out.find("{#nope}") != std::string::npos);
    const auto missing = run({"book", "lint", (broken / "nope").string()});
    CHECK(missing.code == 1);
    CHECK_FALSE(missing.err.empty());
}

TEST_CASE("book list and show see a book given with --book", "[cli][book]") {
    const auto sections = signals::theory::sections().size();
    const auto list = run({"book", "--book", book_dir(), "list"});
    CHECK(list.code == 0);
    CHECK(list.out.find("mini") != std::string::npos);
    CHECK(list.out.find("Мини-книга") != std::string::npos);
    const auto json = run({"book", "--book", book_dir(), "list", "--json"});
    REQUIRE(json.code == 0);
    const auto parsed = nlohmann::json::parse(json.out);
    bool found = false;
    for (const auto& b : parsed) found = found || (b.at("id") == "mini" && b.at("sections") == 4);
    CHECK(found);
    const auto show = run({"book", "--book", book_dir(), "show", "mini:windows"});
    INFO(show.err);
    CHECK(show.code == 0);
    CHECK(show.out.find("Окна  {#mini:windows}") != std::string::npos);
    CHECK(show.out.find("\\frac{1}{2}") != std::string::npos);
    CHECK(run({"book", "show", "dwt-mallat"}).code == 0);
    CHECK(run({"book", "show", "mini:windows"}).code == 2);
    CHECK(signals::theory::sections().size() == sections);
    CHECK(signals::theory::find_book("mini") == nullptr);
}

TEST_CASE("learn lint finds the course's own book and catches a link to a missing section", "[cli][book][learn]") {
    const auto progress = signals::test::temp_path("cli-book-learn.toml").string();
    const auto ok = run({"learn", "--course", course_dir(), "--progress", progress, "lint", "--variants", "1"});
    INFO(ok.out << ok.err);
    CHECK(ok.code == 0);
    const auto copy = signals::test::temp_path("cli-book-course");
    std::filesystem::remove_all(copy);
    std::filesystem::copy(course_dir(), copy, std::filesystem::copy_options::recursive);
    std::ofstream{copy / "course.toml"} << "id = \"booked\"\ntitle = \"Курс\"\nbooks = [" << nlohmann::json(book_dir()).dump() << "]\n";
    std::ofstream{copy / "01-windows" / "chapter.toml"} << "title = \"Окна\"\ntheory = [\"mini:nope\"]\n";
    const auto bad = run({"learn", "--course", copy.string(), "--progress", progress, "lint", "--variants", "1"});
    CHECK(bad.code == 1);
    CHECK(bad.out.find("mini:nope") != std::string::npos);
    CHECK(bad.out.find("01-windows/chapter.toml:2") != std::string::npos);
    std::ofstream{copy / "course.toml"} << "id = \"booked\"\ntitle = \"Курс\"\nbooks = [\"../no-such-book\"]\n";
    std::ofstream{copy / "01-windows" / "chapter.toml"} << "title = \"Окна\"\n";
    const auto lost = run({"learn", "--course", copy.string(), "--progress", progress, "lint", "--variants", "1"});
    CHECK(lost.code == 1);
    CHECK(lost.out.find("no-such-book") != std::string::npos);
}

#ifndef _WIN32
TEST_CASE("an own course keeps its progress apart from the built-in course", "[cli][book][learn]") {
    const auto home = signals::test::temp_path("cli-book-home");
    std::filesystem::remove_all(home);
    const auto config = home / "signals";
    const char* old = std::getenv("XDG_CONFIG_HOME");
    const std::optional<std::string> saved = old ? std::optional<std::string>{old} : std::nullopt;
    REQUIRE(setenv("XDG_CONFIG_HOME", home.string().c_str(), 1) == 0);
    const auto r = run({"learn", "--course", signals::test::learn_fixture("mini").string(), "variant", "3"});
    if (saved) setenv("XDG_CONFIG_HOME", saved->c_str(), 1);
    else unsetenv("XDG_CONFIG_HOME");
    INFO(r.out << r.err);
    CHECK(r.code == 0);
    CHECK(std::filesystem::exists(config / "learn" / "courses" / "mini" / "learn.toml"));
    CHECK_FALSE(std::filesystem::exists(config / "learn.toml"));
}
#endif
