#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <ftxui/component/event.hpp>

#include "i18n/i18n.hpp"
#include "support/paths.hpp"
#include "tui/data/session.hpp"
#include "tui/harness.hpp"
#include "tui/screens/pipeline_model.hpp"
#include "tui/screens/pipeline_screen.hpp"
#include "tui/screens/signal_model.hpp"
#include "tui/screens/signal_screen.hpp"
#include "tui/shell/plot_export.hpp"
#include "svg/svg.hpp"
#include "tui/ui_fixture.hpp"
#include "tui/widgets/text_util.hpp"

using namespace signals::tui;
using namespace std::chrono_literals;
using Catch::Matchers::ContainsSubstring;

namespace {

std::string rows_in(const std::string& frame, const ftxui::Box& box) {
    std::string out;
    int line = 0;
    std::size_t start = 0;
    while (start <= frame.size()) {
        const auto end = frame.find('\n', start);
        if (line >= box.y_min && line <= box.y_max) {
            const auto cps = split_codepoints(frame.substr(start, end == std::string::npos ? std::string::npos : end - start));
            for (int x = std::max(0, box.x_min); x <= box.x_max && x < static_cast<int>(cps.size()); ++x) out += cps[static_cast<std::size_t>(x)];
            out += '\n';
        }
        if (end == std::string::npos) break;
        start = end + 1;
        ++line;
    }
    return out;
}

constexpr const char* kGraph = "pipeline \"marks\" v2\n"
                               "let t_hit = 0.6s\n"
                               "mark 0.2s \"onset\"\n"
                               "mark $t_hit \"hit\"\n"
                               "mark 5s \"late\"\n"
                               "node x = gen(kind=sine, freq=50, rate=1000, duration=1)\n"
                               "probe x as \"x\"\n";

struct PipelineFixture {
    JobRunner jobs{[] {}, 0ms, true};
    std::shared_ptr<UiContext> ui;
    std::shared_ptr<PipelineModel> model = std::make_shared<PipelineModel>();
    std::shared_ptr<PipelineScreen> screen;
    signals::test::Harness h;
    std::string prompt, prefill, answer;

    explicit PipelineFixture(int w = 150, int hgt = 44)
        : ui{signals::test::make_ui(w, hgt)}, screen{(ui->jobs = &jobs, std::make_shared<PipelineScreen>(*ui, model))}, h{screen, w, hgt - 3} {
        screen->set_breakpoint(classify(w, hgt));
        REQUIRE(model->load_text("marks", kGraph));
        ui->ask_text = [this](std::string p, std::string initial, std::function<void(std::string)> done) {
            prompt = std::move(p);
            prefill = std::move(initial);
            done(answer);
        };
        model->run(jobs);
        h.frame();
    }
    void focus(PipelineScreen::Panel panel) {
        for (int k = 0; k < 6 && screen->focused_panel() != panel; ++k) {
            h.send(ftxui::Event::Tab);
            h.frame();
        }
        REQUIRE(screen->focused_panel() == panel);
    }
};

}  // namespace

TEST_CASE("marks of a file survive in the session", "[tui-marks]") {
    const auto file = signals::test::temp_path("marks-session.toml");
    std::filesystem::remove(file);
    const auto audio = std::filesystem::path{"/tmp/talk.wav"};
    {
        SessionStore store{file};
        store.set_marks(audio, {{0.42, "начало фразы"}, {1.5, ""}});
    }
    SessionStore again{file};
    const auto marks = again.marks(audio);
    REQUIRE(marks.size() == 2);
    CHECK(marks[0].at == 0.42);
    CHECK(marks[0].text == "начало фразы");
    CHECK(again.marks("/tmp/other.wav").empty());
}

TEST_CASE("the probe time view draws marks with their text and skips one past the end", "[tui-marks]") {
    PipelineFixture f;
    const auto plot = rows_in(f.h.frame(), f.screen->area("probe_time_plot"));
    CHECK_THAT(plot, ContainsSubstring("onset"));
    CHECK_THAT(plot, ContainsSubstring("hit"));
    CHECK_THAT(plot, !ContainsSubstring("late"));
}

TEST_CASE("t on the probe asks for a mark line and writes it into the graph", "[tui-marks]") {
    PipelineFixture f;
    f.focus(PipelineScreen::kProbe);
    f.answer = "0.8s \"удар\"";
    f.h.send(ftxui::Event::Character('t'));
    CHECK(f.prefill.ends_with("s \"\""));
    REQUIRE(f.model->doc().marks.size() == 4);
    CHECK(f.model->doc().marks.back().at == "0.8s");
    CHECK(f.model->doc().marks.back().text == "удар");
    f.answer = "12000 \"x\"";
    f.h.send(ftxui::Event::Character('t'));
    CHECK(f.model->doc().marks.size() == 4);
    CHECK_THAT(f.screen->notice(), ContainsSubstring("0.42s"));
}

TEST_CASE("the variables panel lists marks, edits one with Enter and removes one with Delete", "[tui-marks]") {
    PipelineFixture f;
    CHECK_THAT(f.h.frame(), ContainsSubstring("mark 0.2s \"onset\""));
    f.focus(PipelineScreen::kVars);
    f.h.send(ftxui::Event::ArrowDown);
    f.answer = "0.25s \"onset\"";
    f.h.send(ftxui::Event::Return);
    CHECK(f.prefill == "0.2s \"onset\"");
    CHECK(f.model->doc().marks.front().at == "0.25s");
    f.h.send(ftxui::Event::Delete);
    REQUIRE(f.model->doc().marks.size() == 2);
    CHECK(f.model->doc().marks.front().text == "hit");
    f.answer = "mark 0.9s \"end\"";
    f.h.send(ftxui::Event::Character('+'));
    REQUIRE(f.model->doc().marks.size() == 3);
    CHECK(f.model->doc().marks.back().text == "end");
}

TEST_CASE("t on the signal marks cursor A, the mark is drawn and an empty text removes it", "[tui-marks]") {
    JobRunner jobs{[] {}, 0ms, true};
    auto ui = signals::test::make_ui(150, 44);
    ui->jobs = &jobs;
    const auto file = signals::test::temp_path("marks-signal.toml");
    std::filesystem::remove(file);
    ui->session = std::make_shared<SessionStore>(file);
    auto signal = std::make_shared<SignalModel>();
    signal->open(signals::test::sample("test.wav"), jobs);
    auto screen = std::make_shared<SignalScreen>(*ui, signal);
    signals::test::Harness h{screen, 150, 41};
    std::string answer = "вдох";
    ui->ask_text = [&](std::string, std::string, std::function<void(std::string)> done) { done(answer); };
    h.frame();
    signal->set_cursor_a(1.0);
    h.send(ftxui::Event::Character('t'));
    const auto marks = ui->session->marks(signal->data()->path);
    REQUIRE(marks.size() == 1);
    CHECK(std::abs(marks.front().at - 1.0) < 1e-9);
    CHECK(marks.front().text == "вдох");
    const auto frame = h.frame();
    CHECK_THAT(rows_in(frame, screen->area("waveform")), ContainsSubstring("вдох"));
    answer = "";
    h.send(ftxui::Event::Character('t'));
    CHECK(ui->session->marks(signal->data()->path).empty());
}

TEST_CASE("the mark parts fit 80x24", "[tui-marks]") {
    PipelineFixture f{80, 24};
    f.focus(PipelineScreen::kVars);
    CHECK_THAT(f.h.frame(), ContainsSubstring("mark 0.2s"));
    f.focus(PipelineScreen::kProbe);
    f.h.send(ftxui::Event::Character('z'));
    CHECK_THAT(rows_in(f.h.frame(), f.screen->area("probe_time_plot")), ContainsSubstring("onset"));
}

TEST_CASE("an exported time plot keeps its marks and regions, the csv does not", "[tui-marks]") {
    PlotExport p;
    p.id = "probe";
    p.title = "x";
    p.spec.x = {0, 1};
    p.spec.y = {-1, 1};
    p.spec.traces.push_back({std::vector<double>{0, 1, 0}, std::vector<double>{0, 0.5, 1}, signals::tui::builtin_theme("dark").trace[0]});
    p.spec.bands.push_back({0.1, 0.3, "speech"});
    p.spec.marks.push_back({0.5, "hit"});
    p.spec.marks.push_back({2.0, "late"});
    const auto chart = to_chart(p, signals::tui::builtin_theme("dark"));
    const auto svg = signals::svg::to_svg(chart);
    CHECK_THAT(svg, ContainsSubstring("speech"));
    CHECK_THAT(svg, ContainsSubstring("hit"));
    CHECK_THAT(svg, !ContainsSubstring("late"));
    CHECK_THAT(signals::svg::to_csv(chart), !ContainsSubstring("hit"));
}
