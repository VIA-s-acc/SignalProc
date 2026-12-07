#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "i18n/i18n.hpp"
#include "theory/books.hpp"
#include "theory/markdown.hpp"
#include "theory/sections.hpp"
#include "support/paths.hpp"

using namespace signals::theory;

namespace {

std::filesystem::path book_fixture(const std::string& name) {
    return std::filesystem::path{SIGNALS_SOURCE_DIR} / "tests" / "fixtures" / "books" / name;
}

struct Registered {
    explicit Registered(Book b) : id{b.id} { register_book(std::move(b)); }
    ~Registered() { forget_book(id); }
    std::string id;
};

std::vector<std::string> ids(const std::vector<Section>& all) {
    std::vector<std::string> out;
    for (const auto& s : all) out.push_back(s.id);
    return out;
}

std::filesystem::path broken_copy(const std::string& name) {
    const auto dir = signals::test::temp_path(name);
    std::filesystem::remove_all(dir);
    std::filesystem::copy(book_fixture("mini"), dir, std::filesystem::copy_options::recursive);
    return dir;
}

void append(const std::filesystem::path& file, const std::string& text) { std::ofstream{file, std::ios::app} << text; }

std::vector<std::string> ref_targets(const std::vector<Block>& blocks) {
    std::vector<std::string> out;
    for (const auto& b : blocks)
        for (const auto& i : b.inlines)
            if (i.kind == Inline::Kind::ref) out.push_back(i.target);
    return out;
}

}  // namespace

TEST_CASE("a sample book loads from several files in order", "[theory][books]") {
    auto book = load_book(book_fixture("mini"));
    REQUIRE(book);
    CHECK(book->id == "mini");
    CHECK(book->format == 1);
    CHECK(book->title() == "Мини-книга");
    const std::vector<std::string> expected{"mini:start", "mini:windows", "mini:leakage", "mini:lti-convolution"};
    CHECK(ids(book->sections()) == expected);
    for (const auto& s : book->sections()) CHECK(s.book == "mini");
    CHECK(book->sections()[1].title == "Окна");
    REQUIRE(book->sections()[2].parent);
    CHECK(*book->sections()[2].parent == 1);
    const signals::LanguageScope en{signals::Language::en};
    CHECK(book->title() == "Mini book");
    CHECK(ids(book->sections()) == expected);
    CHECK(book->sections()[1].title == "Windows");
}

TEST_CASE("a short reference finds the book's own section first", "[theory][books]") {
    auto book = load_book(book_fixture("mini"));
    REQUIRE(book);
    const Registered guard{std::move(*book)};
    const auto* start = find_section("mini:start");
    REQUIRE(start);
    const auto targets = ref_targets(parse_markdown(own_body(*start)));
    CHECK(std::ranges::find(targets, "mini:windows") != targets.end());
    CHECK(std::ranges::find(targets, "mini:lti-convolution") != targets.end());
    CHECK(std::ranges::find(targets, "haar-walkthrough") != targets.end());
    CHECK(std::ranges::find(targets, "lti-convolution") == targets.end());
    const auto* windows = find_section("mini:windows");
    REQUIRE(windows);
    const auto links = ref_targets(parse_markdown(own_body(*windows)));
    CHECK(std::ranges::find(links, "mini:lti-convolution") != links.end());
    CHECK(std::ranges::find(links, "card:fir_design") != links.end());
}

TEST_CASE("an own book never hides a built-in section", "[theory][books]") {
    const auto builtin = sections().size();
    {
        auto book = load_book(book_fixture("mini"));
        REQUIRE(book);
        const Registered guard{std::move(*book)};
        CHECK(sections().size() == builtin + 4);
        const auto* own = find_section("lti-convolution");
        REQUIRE(own);
        CHECK(own->book.empty());
        CHECK_FALSE(own->number.empty());
        REQUIRE(find_section("mini:lti-convolution"));
        CHECK(find_section("mini:lti-convolution")->book == "mini");
        REQUIRE(find_book("mini"));
        const auto& all = sections();
        const auto at = index_of(*find_section("mini:leakage"));
        REQUIRE(all[at].parent);
        CHECK(all[*all[at].parent].id == "mini:windows");
        CHECK_FALSE(search_sections("утечка").empty());
        CHECK(all[search_sections("утечка").front()].id == "mini:leakage");
    }
    CHECK(sections().size() == builtin);
    CHECK(find_section("mini:windows") == nullptr);
    CHECK(search_sections("утечка между").empty());
}

TEST_CASE("book lint passes the sample book", "[theory][books]") {
    auto book = load_book(book_fixture("mini"));
    REQUIRE(book);
    const auto issues = lint_book(*book);
    for (const auto& i : issues) INFO(i.file.filename().string() << ":" << i.line << " " << i.message);
    CHECK(issues.empty());
}

TEST_CASE("book lint names the file and line of a broken link, a repeated section and a bad formula", "[theory][books]") {
    const auto dir = broken_copy("book-lint-broken");
    append(dir / "01-windows.ru.md", "\nБитая ссылка: {#nope}.\n");
    append(dir / "02-convolution.ru.md", "\n## Ещё окна {#windows}\n\nФормула $\\frac{1}{$ не разбирается.\n");
    auto book = load_book(dir);
    REQUIRE(book);
    const auto issues = lint_book(*book);
    const auto has = [&](const std::string& file, int line, const std::string& part) {
        return std::ranges::any_of(issues, [&](const BookIssue& i) {
            return i.file.filename() == file && i.line == line && i.message.find(part) != std::string::npos;
        });
    };
    for (const auto& i : issues) INFO(i.file.filename().string() << ":" << i.line << " " << i.message);
    CHECK(has("01-windows.ru.md", 13, "nope"));
    CHECK(has("02-convolution.ru.md", 5, "windows"));
    CHECK(has("02-convolution.ru.md", 7, "\\frac{1}{"));
    CHECK(issues.size() == 3);
}

TEST_CASE("a book of a newer format asks to update the program", "[theory][books]") {
    const auto dir = broken_copy("book-format-2");
    std::ofstream{dir / "book.toml"} << "format = 2\nid = \"mini\"\ntitle = \"Мини-книга\"\n";
    auto book = load_book(dir);
    REQUIRE_FALSE(book);
    CHECK(book.error().message.find("2") != std::string::npos);
    CHECK(book.error().message.find("book.toml") != std::string::npos);
    CHECK(book.error().message.find(signals::tr("book.error.update")) != std::string::npos);
}

TEST_CASE("a book needs a valid id and some text", "[theory][books]") {
    const auto dir = broken_copy("book-bad-id");
    std::ofstream{dir / "book.toml"} << "format = 1\nid = \"a:b\"\n";
    CHECK_FALSE(load_book(dir));
    std::ofstream{dir / "book.toml"} << "format = 1\n";
    auto named = load_book(dir);
    REQUIRE(named);
    CHECK(named->id == "book-bad-id");
    CHECK(named->title() == "book-bad-id");
    const auto empty = signals::test::temp_path("book-empty");
    std::filesystem::remove_all(empty);
    std::filesystem::create_directories(empty);
    std::ofstream{empty / "book.toml"} << "format = 1\nid = \"empty\"\n";
    CHECK_FALSE(load_book(empty));
    CHECK_FALSE(load_book(signals::test::temp_path("book-missing-dir")));
}

TEST_CASE("user books live in the books folder of the settings", "[theory][books]") {
    const auto env = [](std::string_view key) -> std::optional<std::string> {
        if (key == "XDG_CONFIG_HOME") return std::string{"/cfg"};
        return std::nullopt;
    };
    REQUIRE(user_books_dir(env));
    CHECK(*user_books_dir(env) == std::filesystem::path{"/cfg"} / "signals" / "books");
    const auto root = signals::test::temp_path("books-root");
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    std::filesystem::copy(book_fixture("mini"), root / "b", std::filesystem::copy_options::recursive);
    std::filesystem::create_directories(root / "a-not-a-book");
    const auto found = book_dirs(root);
    REQUIRE(found.size() == 1);
    CHECK(found.front().filename() == "b");
}

TEST_CASE("a book cannot take a link scheme as its id", "[theory][books]") {
    const auto dir = broken_copy("book-scheme-id");
    for (const char* id : {"task", "card", "view", "source"}) {
        INFO(id);
        std::ofstream{dir / "book.toml"} << "format = 1\nid = \"" << id << "\"\n";
        CHECK_FALSE(load_book(dir));
    }
}

TEST_CASE("a book opened as . takes the folder name", "[theory][books]") {
    const auto dir = broken_copy("book-dot-path");
    std::ofstream{dir / "book.toml"} << "format = 1\n";
    std::filesystem::create_directories(dir / "sub");
    const auto here = std::filesystem::current_path();
    std::filesystem::current_path(dir);
    auto book = load_book(".");
    std::filesystem::current_path(dir / "sub");
    auto up = load_book("..");
    std::filesystem::current_path(here);
    REQUIRE(book);
    CHECK(book->id == "book-dot-path");
    REQUIRE(up);
    CHECK(up->id == "book-dot-path");
}
