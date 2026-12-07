#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <ftxui/component/event.hpp>

#include "learn/task.hpp"
#include "support/paths.hpp"
#include "theory/books.hpp"
#include "theory/sections.hpp"
#include "tui/data/learn_state.hpp"
#include "tui/data/library.hpp"
#include "tui/data/session.hpp"
#include "tui/harness.hpp"
#include "tui/screens/pipeline_model.hpp"
#include "tui/screens/theory_navigator.hpp"
#include "tui/screens/theory_screen.hpp"
#include "tui/ui_fixture.hpp"

using namespace signals::tui;
using signals::test::Harness;

namespace {

std::filesystem::path book_fixture() { return std::filesystem::path{SIGNALS_SOURCE_DIR} / "tests" / "fixtures" / "books" / "mini"; }

std::filesystem::path fresh(const std::string& name) {
    const auto dir = signals::test::temp_path(name);
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

struct BooksFixture {
    signals::theory::BooksScope scope;
    std::shared_ptr<UiContext> ui;
    std::shared_ptr<TheoryNavigator> nav = std::make_shared<TheoryNavigator>();
    std::shared_ptr<TheoryScreen> screen;
    Harness h;
    std::string chosen_title, notice;
    std::vector<Command> choices;
    std::string answer;

    explicit BooksFixture(int w = 150, int hgt = 44)
        : ui{signals::test::make_ui(w, hgt)}, screen{std::make_shared<TheoryScreen>(*ui, nav, TheoryScreen::Mode::tutorial)}, h{screen, w, hgt - 3} {
        screen->set_breakpoint(classify(w, hgt));
        ui->open_theory = [this](TheoryPage page) { nav->open(std::move(page)); };
        ui->choose = [this](std::string title, std::vector<Command> items) {
            chosen_title = std::move(title);
            choices = std::move(items);
        };
        ui->ask_text = [this](std::string, std::string, std::function<void(std::string)> done) { done(answer); };
        ui->notice = [this](std::string text) { notice = std::move(text); };
        h.frame();
    }

    const Command* choice(std::string_view id) const {
        const auto it = std::ranges::find_if(choices, [&](const Command& c) { return c.id == id; });
        return it == choices.end() ? nullptr : &*it;
    }

    void type(std::string_view s) {
        for (char c : s) h.send(ftxui::Event::Character(c));
    }

    std::string current() const { return nav->current() ? nav->current()->link.id : std::string{}; }
};

void register_mini() {
    auto book = signals::theory::load_book(book_fixture());
    REQUIRE(book);
    signals::theory::register_book(std::move(*book));
}

}  // namespace

TEST_CASE("k picks a book and the contents show only that book", "[tui][books]") {
    BooksFixture f;
    register_mini();
    auto frame = f.h.frame();
    CHECK(frame.find("Книга: Учебник Signals") != std::string::npos);
    f.h.send(ftxui::Event::Character('k'));
    CHECK(f.chosen_title == "Книги");
    REQUIRE(f.choice("book.builtin"));
    REQUIRE(f.choice("book.open"));
    const auto* mini = f.choice("book.pick.mini");
    REQUIRE(mini);
    CHECK(mini->title.find("Мини-книга") != std::string::npos);
    mini->run();
    CHECK(f.current() == "mini:start");
    frame = f.h.frame();
    CHECK(frame.find("Книга: Мини-книга") != std::string::npos);
    CHECK(frame.find("4 раздела") != std::string::npos);
    CHECK(frame.find("Окна") != std::string::npos);
    CHECK(frame.find("Свёртка своими словами") != std::string::npos);
    CHECK(frame.find("Соглашения") == std::string::npos);
    const auto toc = f.screen->area("toc:mini:windows");
    REQUIRE(toc.x_max >= toc.x_min);
    f.h.click(toc.x_min + 1, toc.y_min);
    CHECK(f.current() == "mini:windows");
    frame = f.h.frame();
    CHECK(frame.find("Утечка") != std::string::npos);
    f.h.send(ftxui::Event::Character('k'));
    REQUIRE(f.choice("book.builtin"));
    f.choice("book.builtin")->run();
    CHECK(signals::theory::find_section(f.current()));
    CHECK(signals::theory::find_section(f.current())->book.empty());
}

TEST_CASE("search looks through every book and names the book of each hit", "[tui][books]") {
    BooksFixture f;
    register_mini();
    f.h.send(ftxui::Event::Character('/'));
    f.type("свёртк");
    const auto frame = f.h.frame();
    CHECK(frame.find("Свёртка своими") != std::string::npos);
    CHECK(frame.find("… · mini") != std::string::npos);
    CHECK(frame.find(" · Signals") != std::string::npos);
    CHECK(frame.find(" из " + std::to_string(signals::theory::sections().size())) != std::string::npos);
    f.h.send(ftxui::Event::Escape);
    f.h.send(ftxui::Event::Character('/'));
    f.type("утечка");
    f.h.send(ftxui::Event::Return);
    CHECK(f.current() == "mini:leakage");
}

TEST_CASE("a link leads into the built-in book and back returns to the own book", "[tui][books]") {
    BooksFixture f;
    register_mini();
    f.nav->open({{TheoryLink::Kind::section, "mini:start"}});
    f.h.frame();
    for (int i = 0; i < 8 && f.screen->focused_target() != "#haar-walkthrough"; ++i) f.h.send(ftxui::Event::Tab);
    REQUIRE(f.screen->focused_target() == "#haar-walkthrough");
    f.h.send(ftxui::Event::Return);
    CHECK(f.current() == "haar-walkthrough");
    CHECK(f.h.frame().find("Книга: Учебник Signals") != std::string::npos);
    f.h.send(ftxui::Event::Character('b'));
    CHECK(f.current() == "mini:start");
    CHECK(f.h.frame().find("Книга: Мини-книга") != std::string::npos);
    for (int i = 0; i < 8 && f.screen->focused_target() != "#mini:windows"; ++i) f.h.send(ftxui::Event::Tab);
    REQUIRE(f.screen->focused_target() == "#mini:windows");
    f.h.send(ftxui::Event::Return);
    CHECK(f.current() == "mini:windows");
}

TEST_CASE("opening a book with problems lists them and still opens the book", "[tui][books]") {
    BooksFixture f;
    const auto dir = fresh("tui-book-broken") / "mini";
    std::filesystem::copy(book_fixture(), dir, std::filesystem::copy_options::recursive);
    std::ofstream{dir / "ru.md", std::ios::app} << "\nСм. {#nope}.\n";
    f.answer = dir.string();
    f.h.send(ftxui::Event::Character('O'));
    REQUIRE(signals::theory::find_book("mini"));
    CHECK(f.current() == "mini:start");
    CHECK(f.chosen_title.find("Проблемы в книге «Мини-книга»: 1") != std::string::npos);
    REQUIRE(f.choices.size() == 1);
    CHECK(f.choices.front().title.find("ru.md:5") != std::string::npos);
    CHECK(f.choices.front().title.find("{#nope}") != std::string::npos);
    CHECK(f.notice.find("проблем в ней: 1") != std::string::npos);
    f.answer = (dir / "missing").string();
    f.h.send(ftxui::Event::Character('O'));
    CHECK(f.notice.find("папки книги нет") != std::string::npos);
}

TEST_CASE("an opened book stays in the session and opens again after a restart", "[tui][books]") {
    const auto dir = fresh("tui-book-session");
    const auto file = dir / "session.toml";
    {
        BooksFixture f;
        f.ui->session = std::make_shared<SessionStore>(file);
        f.answer = book_fixture().string();
        f.h.send(ftxui::Event::Character('O'));
        REQUIRE(signals::theory::find_book("mini"));
        CHECK(f.notice.find("Книга «Мини-книга» открыта: 4 раздела") != std::string::npos);
    }
    CHECK(signals::theory::find_book("mini") == nullptr);
    const signals::theory::BooksScope scope;
    auto ui = signals::test::make_ui(150, 44);
    ui->session = std::make_shared<SessionStore>(file);
    REQUIRE(ui->session->books().size() == 1);
    CHECK(restore_books(*ui, {}).empty());
    CHECK(signals::theory::find_book("mini"));
}

TEST_CASE("an own book can be copied to my books and closed", "[tui][books]") {
    BooksFixture f;
    const auto dir = fresh("tui-book-copy");
    f.ui->session = std::make_shared<SessionStore>(dir / "session.toml");
    f.ui->user_books = dir / "books";
    f.answer = book_fixture().string();
    f.h.send(ftxui::Event::Character('O'));
    REQUIRE(f.ui->session->books().size() == 1);
    auto commands = f.screen->commands();
    const auto copy = std::ranges::find_if(commands, [](const Command& c) { return c.id == "book.copy"; });
    REQUIRE(copy != commands.end());
    copy->run();
    CHECK(std::filesystem::exists(dir / "books" / "mini" / "book.toml"));
    CHECK(f.ui->session->books().empty());
    REQUIRE(signals::theory::find_book("mini"));
    CHECK(signals::theory::find_book("mini")->dir == dir / "books" / "mini");
    commands = f.screen->commands();
    CHECK(std::ranges::none_of(commands, [](const Command& c) { return c.id == "book.copy"; }));
    const auto close = std::ranges::find_if(commands, [](const Command& c) { return c.id == "book.close"; });
    REQUIRE(close != commands.end());
    close->run();
    CHECK(signals::theory::find_book("mini") == nullptr);
    CHECK(signals::theory::find_section(f.current()));
    CHECK(signals::theory::find_section(f.current())->book.empty());
    CHECK(f.notice == "Книга «Мини-книга» закрыта");
    const signals::theory::BooksScope scope;
    auto restart = signals::test::make_ui(150, 44);
    restart->user_books = dir / "books";
    CHECK(restore_books(*restart, {}).empty());
    CHECK(signals::theory::find_book("mini"));
}

TEST_CASE("a section of an own book lists the tasks of the open course", "[tui][books]") {
    BooksFixture f;
    register_mini();
    auto files = signals::learn::read_course_dir(signals::test::learn_fixture("booked"));
    REQUIRE(files);
    auto course = signals::learn::load_course(*files);
    REQUIRE(course);
    f.ui->learn = std::make_shared<LearnState>(*course, std::filesystem::path{}, std::make_shared<PipelineModel>());
    f.nav->open({{TheoryLink::Kind::section, "mini:windows"}});
    const auto frame = f.h.frame();
    CHECK(frame.find("Задания:") != std::string::npos);
    CHECK(frame.find("1.1 Знаменатель окна") != std::string::npos);
}

TEST_CASE("a long own book scrolls its contents at 80x24 and 150x44", "[tui][books]") {
    const auto dir = fresh("tui-book-long") / "long";
    std::filesystem::create_directories(dir);
    std::ofstream{dir / "book.toml"} << "format = 1\nid = \"long\"\ntitle = \"Длинная книга с очень длинным названием для узкого экрана\"\n";
    {
        std::ofstream ru{dir / "ru.md"};
        for (int i = 1; i <= 40; ++i) ru << "## Глава " << i << " {#ch" << i << "}\n\nТекст главы " << i << ".\n\n";
    }
    for (auto [w, hgt] : {std::pair{150, 44}, std::pair{80, 24}}) {
        BooksFixture f{w, hgt};
        auto book = signals::theory::load_book(dir);
        REQUIRE(book);
        signals::theory::register_book(std::move(*book));
        f.nav->open({{TheoryLink::Kind::section, "long:ch1"}});
        f.h.send(ftxui::Event::Character('t'));
        auto frame = f.h.frame();
        INFO(frame);
        CHECK(frame.find("Книга: Длинная") != std::string::npos);
        CHECK(frame.find("Глава 1") != std::string::npos);
        CHECK(frame.find("Глава 40") == std::string::npos);
        CHECK(frame.find("▼") != std::string::npos);
        f.h.send(ftxui::Event::End);
        frame = f.h.frame();
        CHECK(frame.find("Глава 40") != std::string::npos);
        f.h.send(ftxui::Event::Return);
        CHECK(f.current() == "long:ch40");
        if (w >= 150) {
            f.h.send(ftxui::Event::Character('z'));
            CHECK(f.h.frame().find("Текст главы 40") != std::string::npos);
            f.h.send(ftxui::Event::Character('z'));
        }
        f.h.send(ftxui::Event::Tab);
        f.h.frame();
    }
}

TEST_CASE("a book in a subfolder of my books is kept in the session", "[tui][books]") {
    BooksFixture f;
    const auto dir = fresh("tui-book-subfolder");
    f.ui->session = std::make_shared<SessionStore>(dir / "session.toml");
    f.ui->user_books = dir / "books";
    std::filesystem::create_directories(dir / "books" / "collection");
    std::filesystem::copy(book_fixture(), dir / "books" / "collection" / "mini", std::filesystem::copy_options::recursive);
    std::filesystem::copy(book_fixture(), dir / "books" / "direct", std::filesystem::copy_options::recursive);
    f.answer = (dir / "books" / "direct").string();
    f.h.send(ftxui::Event::Character('O'));
    CHECK(f.ui->session->books().empty());
    f.answer = (dir / "books" / "collection" / "mini").string();
    f.h.send(ftxui::Event::Character('O'));
    CHECK(f.ui->session->books().size() == 1);
}
