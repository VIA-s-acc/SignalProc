#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <ftxui/component/event.hpp>

#include "audio/manual_sink.hpp"
#include "learn/progress.hpp"
#include "support/paths.hpp"
#include "theory/books.hpp"
#include "tui/app_screens.hpp"
#include "tui/data/learn_state.hpp"
#include "tui/data/library.hpp"
#include "tui/data/session.hpp"
#include "tui/harness.hpp"
#include "tui/shell/shell.hpp"
#include "tui/ui_fixture.hpp"

using namespace signals::tui;
using signals::test::Harness;
using namespace std::chrono_literals;

namespace {

std::filesystem::path fresh(const std::string& name) {
    const auto dir = signals::test::temp_path(name);
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

struct App {
    signals::theory::BooksScope scope;
    std::filesystem::path dir;
    JobRunner jobs{[] {}, 0ms, true};
    signals::test::ManualSink* raw = nullptr;
    signals::audio::Player player = signals::test::manual_player(raw);
    std::shared_ptr<UiContext> ui;
    AppModels models = make_app_models();
    std::vector<std::shared_ptr<TabScreen>> screens;
    Harness shell;
    std::string notice;

    App(const std::string& name, int w = 150, int h = 44) : dir{fresh(name)}, ui{signals::test::make_ui(w, h)} {
        ui->jobs = &jobs;
        ui->player = &player;
        ui->session = std::make_shared<SessionStore>(dir / "session.toml");
        models.learn = std::make_shared<LearnState>(signals::learn::builtin_course(), dir, models.pipeline);
        screens = make_app_screens(*ui, models);
        shell = Harness{make_shell(*ui, screens, [] {}), w, h};
        ui->notice = [this](std::string text) { notice = std::move(text); };
    }
};

std::filesystem::path mini() { return signals::test::learn_fixture("mini"); }

}  // namespace

TEST_CASE("an own course opens in the tasks tab", "[tui][own_course]") {
    App app{"tui-own-course-open"};
    auto opened = open_course_dir(*app.ui, mini());
    REQUIRE(opened);
    CHECK(opened->empty());
    CHECK(app.models.learn->course_id() == "mini");
    app.ui->navigate("learn", {});
    const auto frame = app.shell.frame();
    CHECK(frame.find("Мини-курс · 0/4 · вариант 1") != std::string::npos);
    CHECK(frame.find("1.1 Сумма") != std::string::npos);
    CHECK(app.ui->session->course() == std::filesystem::absolute(mini()).lexically_normal());
}

TEST_CASE("the progress of an own course is kept apart from the built-in one", "[tui][own_course]") {
    App app{"tui-own-course-progress"};
    app.models.learn->select("4.3");
    REQUIRE(open_course_dir(*app.ui, mini()));
    CHECK(app.models.learn->active_task() == nullptr);
    app.models.learn->select("1.1");
    CHECK(std::filesystem::exists(app.dir / "learn" / "courses" / "mini" / "learn.toml"));
    CHECK(signals::learn::load_progress(signals::learn::progress_path(app.dir)).progress.active == "4.3");
    open_builtin_course(*app.ui);
    REQUIRE(app.models.learn->active_task());
    CHECK(app.models.learn->active_task()->id == "4.3");
    CHECK(app.ui->session->course().empty());
    REQUIRE(open_course_dir(*app.ui, mini()));
    REQUIRE(app.models.learn->active_task());
    CHECK(app.models.learn->active_task()->id == "1.1");
}

TEST_CASE("open a course from the palette and keep it in the session", "[tui][own_course]") {
    App app{"tui-own-course-palette"};
    app.ui->ask_text = [](std::string, std::string, std::function<void(std::string)> done) { done(mini().string()); };
    app.ui->open_palette("Открыть курс");
    auto frame = app.shell.frame();
    CHECK(frame.find("Открыть курс…") != std::string::npos);
    app.shell.send(ftxui::Event::Return);
    CHECK(app.models.learn->course_id() == "mini");
    CHECK(app.notice.find("Мини-курс") != std::string::npos);
    CHECK(app.notice.find("4 задания") != std::string::npos);
    SessionStore again{app.dir / "session.toml"};
    CHECK(again.course() == std::filesystem::absolute(mini()).lexically_normal());
    app.ui->open_palette("встроенному");
    frame = app.shell.frame();
    CHECK(frame.find("Вернуться к встроенному курсу") != std::string::npos);
    app.shell.send(ftxui::Event::Return);
    CHECK(app.models.learn->course_id().empty());
}

TEST_CASE("the task strip, F2 and F3 work with an own course", "[tui][own_course]") {
    App app{"tui-own-course-strip"};
    REQUIRE(open_course_dir(*app.ui, mini()));
    app.models.learn->select("1.2");
    auto frame = app.shell.frame();
    CHECK(frame.find("1.2 Удвоение") != std::string::npos);
    app.models.learn->start(*app.ui);
    CHECK(std::filesystem::exists(signals::learn::work_path(app.dir / "learn" / "courses" / "mini", "1.2", 1)));
    app.shell.send(ftxui::Event::F2);
    CHECK(app.models.learn->view().last);
    app.shell.send(ftxui::Event::F3);
    CHECK(app.models.learn->view().progress.tasks.at("1.2").hints == 1);
}

TEST_CASE("a book that the course carries appears in the tutorial", "[tui][own_course]") {
    App app{"tui-own-course-book"};
    CHECK(signals::theory::find_book("mini") == nullptr);
    auto opened = open_course_dir(*app.ui, signals::test::learn_fixture("booked"));
    REQUIRE(opened);
    CHECK(opened->empty());
    REQUIRE(signals::theory::find_book("mini"));
    app.ui->open_theory({{TheoryLink::Kind::section, "mini:windows"}});
    auto frame = app.shell.frame();
    CHECK(frame.find("Книга: Мини-книга") != std::string::npos);
    CHECK(frame.find("1.1 Знаменатель окна") != std::string::npos);
    open_builtin_course(*app.ui);
    CHECK(signals::theory::find_book("mini") == nullptr);
    frame = app.shell.frame();
    CHECK(frame.find("Книга: Мини-книга") == std::string::npos);
    CHECK(frame.find("1.1 Знаменатель окна") == std::string::npos);
}

TEST_CASE("the books of a course leave with the course unless the user opened them", "[tui][own_course]") {
    App app{"tui-own-course-books-leave"};
    const auto booked = signals::test::learn_fixture("booked");
    REQUIRE(open_course_dir(*app.ui, booked));
    REQUIRE(signals::theory::find_book("mini"));
    REQUIRE(open_course_dir(*app.ui, mini()));
    CHECK(signals::theory::find_book("mini") == nullptr);
    REQUIRE(open_book(*app.ui, std::filesystem::path{SIGNALS_SOURCE_DIR} / "tests" / "fixtures" / "books" / "mini"));
    REQUIRE(open_course_dir(*app.ui, booked));
    open_builtin_course(*app.ui);
    CHECK(signals::theory::find_book("mini"));
}

TEST_CASE("a course from the command line is not kept in the session", "[tui][own_course]") {
    App app{"tui-own-course-once"};
    REQUIRE(open_course_dir(*app.ui, mini(), false));
    CHECK(app.models.learn->course_id() == "mini");
    CHECK(app.ui->session->course().empty());
}

TEST_CASE("a broken course folder leaves the current course in place", "[tui][own_course]") {
    App app{"tui-own-course-broken"};
    auto opened = open_course_dir(*app.ui, app.dir / "nothing");
    CHECK_FALSE(opened);
    CHECK(app.models.learn->course_id().empty());
}
