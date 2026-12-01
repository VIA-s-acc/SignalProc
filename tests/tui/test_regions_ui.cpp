#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ftxui/component/event.hpp>

#include "core/error.hpp"
#include "i18n/i18n.hpp"
#include "pipeline/flatten.hpp"
#include "pipeline/migrate.hpp"
#include "support/paths.hpp"
#include "tui/harness.hpp"
#include "tui/screens/pipeline_model.hpp"
#include "tui/screens/pipeline_screen.hpp"
#include "tui/screens/region_ui.hpp"
#include "tui/screens/signal_model.hpp"
#include "tui/screens/signal_screen.hpp"
#include "tui/ui_fixture.hpp"
#include "tui/widgets/text_util.hpp"

using namespace signals::tui;
using namespace std::chrono_literals;
using Catch::Matchers::ContainsSubstring;

namespace {

constexpr const char* kGraph = "pipeline \"regions\" v2\n"
                               "let lv = 2\n"
                               "region speech = 0.2s..0.4s\n"
                               "node x = gen(kind=sine, freq=50, rate=1000, duration=1)\n"
                               "node a = take(region=$speech)\n"
                               "node d = dwt(wavelet=db2, levels=$lv)\n"
                               "x -> a\n"
                               "x -> d\n"
                               "probe x as \"x\"\n";

struct Fixture {
    JobRunner jobs{[] {}, 0ms, true};
    std::shared_ptr<UiContext> ui;
    std::shared_ptr<PipelineModel> model = std::make_shared<PipelineModel>();
    std::shared_ptr<PipelineScreen> screen;
    signals::test::Harness h;
    std::string prompt, answer;

    explicit Fixture(int w = 150, int hgt = 44)
        : ui{signals::test::make_ui(w, hgt)}, screen{(ui->jobs = &jobs, std::make_shared<PipelineScreen>(*ui, model))}, h{screen, w, hgt - 3} {
        screen->set_breakpoint(classify(w, hgt));
        REQUIRE(model->load_text("regions", kGraph));
        ui->ask_text = [this](std::string p, std::string, std::function<void(std::string)> done) {
            prompt = std::move(p);
            done(answer);
        };
        model->run(jobs);
        h.frame();
    }
    const signals::pipeline::LetDecl* let(std::string_view name) const {
        const auto& lets = model->doc().lets;
        const auto it = std::ranges::find(lets, name, &signals::pipeline::LetDecl::name);
        return it == lets.end() ? nullptr : &*it;
    }
    void focus(PipelineScreen::Panel panel) {
        for (int k = 0; k < 6 && screen->focused_panel() != panel; ++k) {
            h.send(ftxui::Event::Tab);
            h.frame();
        }
        REQUIRE(screen->focused_panel() == panel);
        h.frame();
    }
};

std::string row_in(const std::string& frame, int y, int x0, int x1) {
    int line = 0;
    std::size_t start = 0;
    while (line < y && start != std::string::npos) {
        start = frame.find('\n', start);
        if (start != std::string::npos) ++start;
        ++line;
    }
    if (start == std::string::npos) return {};
    const auto end = frame.find('\n', start);
    const auto cps = signals::tui::split_codepoints(frame.substr(start, end == std::string::npos ? std::string::npos : end - start));
    std::string out;
    for (int x = std::max(0, x0); x <= x1 && x < static_cast<int>(cps.size()); ++x) out += cps[static_cast<std::size_t>(x)];
    return out;
}

}  // namespace

TEST_CASE("the model puts a region into the graph and updates it", "[tui-regions]") {
    Fixture f;
    const auto added = f.model->put_region("click", "0.5s..0.6s");
    REQUIRE(added);
    CHECK(*added);
    REQUIRE(f.let("click"));
    CHECK(f.let("click")->region);
    const auto updated = f.model->put_region("speech", "0.1s..0.3s");
    REQUIRE(updated);
    CHECK_FALSE(*updated);
    CHECK(f.let("speech")->value == "0.1s..0.3s");
    CHECK_FALSE(f.model->put_region("lv", "0s..1s"));
    CHECK_FALSE(f.model->put_region("two words", "0s..1s"));
    CHECK_FALSE(f.model->put_region("late", "2s..1s"));
    REQUIRE(f.model->undo());
    CHECK(f.let("speech")->value == "0.2s..0.4s");
}

TEST_CASE("renaming a variable or a region renames every use", "[tui-regions]") {
    Fixture f;
    REQUIRE(f.model->rename_variable("speech", "talk"));
    CHECK_FALSE(f.let("speech"));
    REQUIRE(f.let("talk"));
    CHECK(f.let("talk")->region);
    CHECK(f.model->doc().nodes.at(1).params.at("region") == "$talk");
    REQUIRE(f.model->rename_variable("lv", "depth"));
    CHECK(f.model->doc().nodes.at(2).params.at("levels") == "$depth");
    CHECK_FALSE(f.model->rename_variable("depth", "talk"));
    CHECK_FALSE(f.model->rename_variable("depth", "9x"));
    CHECK_FALSE(f.model->rename_variable("nope", "other"));
}

TEST_CASE("the regions of a document resolve their variables", "[tui-regions]") {
    const auto loaded = signals::pipeline::load_sig("pipeline \"r\" v2\nlet t = 0.5s\nregion a = 0s..$t, 1s..2s\nregion b = 100..200\nregion bad = 2s..1s\nlet n = 3\n");
    REQUIRE(loaded);
    const auto regions = signals::pipeline::regions_of(loaded->doc);
    REQUIRE(regions.size() == 2);
    CHECK(regions[0].name == "a");
    REQUIRE(regions[0].intervals.size() == 2);
    CHECK(regions[0].intervals[0].to == 0.5);
    CHECK(regions[1].name == "b");
    CHECK_FALSE(regions[1].intervals[0].seconds);
}

TEST_CASE("the variables panel marks regions, renames with n and adds a region with plus", "[tui-regions]") {
    Fixture f;
    CHECK_THAT(f.h.frame(), ContainsSubstring("region speech = 0.2s..0.4s"));
    f.focus(PipelineScreen::kVars);
    f.h.send(ftxui::Event::ArrowDown);
    f.answer = "talk";
    f.h.send(ftxui::Event::Character('n'));
    CHECK_THAT(f.prompt, ContainsSubstring("speech"));
    REQUIRE(f.let("talk"));
    CHECK(f.model->doc().nodes.at(1).params.at("region") == "$talk");
    f.answer = "region click = 0.5s..0.6s";
    f.h.send(ftxui::Event::Character('+'));
    REQUIRE(f.let("click"));
    CHECK(f.let("click")->region);
}

TEST_CASE("region strips with their names are drawn on the probe time view", "[tui-regions]") {
    Fixture f;
    const auto frame = f.h.frame();
    const auto box = f.screen->area("probe_time_plot");
    REQUIRE(box.x_max > box.x_min);
    bool named = false;
    for (int y = box.y_min; y <= box.y_max && !named; ++y) named = row_in(frame, y, box.x_min, box.x_max).find("speech") != std::string::npos;
    CHECK(named);
}

TEST_CASE("ctrl-drag on the probe selects a span and g puts it into the graph", "[tui-regions]") {
    Fixture f;
    f.focus(PipelineScreen::kProbe);
    const auto box = f.screen->area("probe_time_plot");
    REQUIRE(box.x_max - box.x_min > 20);
    const int y = (box.y_min + box.y_max) / 2;
    const int x0 = box.x_min + (box.x_max - box.x_min) / 2, x1 = box.x_max - 2;
    f.h.drag(x0, y, x1, y, true);
    f.h.frame();
    f.answer = "tail";
    f.h.send(ftxui::Event::Character('g'));
    CHECK_THAT(f.prompt, ContainsSubstring("speech"));
    REQUIRE(f.let("tail"));
    CHECK(f.let("tail")->region);
    const auto parsed = signals::pipeline::parse_region(f.let("tail")->value);
    REQUIRE(parsed);
    REQUIRE(parsed->size() == 1);
    CHECK(parsed->front().seconds);
    CHECK(parsed->front().from > 0.3);
    CHECK(parsed->front().to > parsed->front().from);
}

TEST_CASE("without a selection g takes the visible part of the probe", "[tui-regions]") {
    Fixture f;
    f.focus(PipelineScreen::kProbe);
    f.answer = "all";
    f.h.send(ftxui::Event::Character('g'));
    REQUIRE(f.let("all"));
    const auto parsed = signals::pipeline::parse_region(f.let("all")->value);
    REQUIRE(parsed);
    CHECK(parsed->front().from == 0);
    CHECK(parsed->front().to > 0.9);
}

TEST_CASE("g on the signal puts the selection into the open graph", "[tui-regions]") {
    JobRunner jobs{[] {}, 0ms, true};
    auto ui = signals::test::make_ui(150, 44);
    ui->jobs = &jobs;
    auto signal = std::make_shared<SignalModel>();
    signal->open(signals::test::sample("test.wav"), jobs);
    auto screen = make_signal_screen(*ui, signal);
    signals::test::Harness h{screen, 150, 41};
    std::vector<std::pair<std::string, std::string>> put;
    ui->put_region = [&](std::string name, std::string value) -> signals::core::Result<std::string> {
        put.emplace_back(std::move(name), std::move(value));
        return std::string{"ok"};
    };
    ui->region_names = [] { return std::vector<std::string>{"speech"}; };
    std::string prompt;
    ui->ask_text = [&](std::string p, std::string, std::function<void(std::string)> done) {
        prompt = std::move(p);
        done("speech");
    };
    h.frame();
    signal->select(0.5, 1.25);
    h.send(ftxui::Event::Character('g'));
    REQUIRE(put.size() == 1);
    CHECK(put.front().first == "speech");
    CHECK(put.front().second == "0.5s..1.25s");
    CHECK_THAT(prompt, ContainsSubstring("speech"));
    bool listed = false;
    for (const auto& c : screen->commands()) listed = listed || c.id == "signal.region";
    CHECK(listed);
}

TEST_CASE("the region parts fit 80x24", "[tui-regions]") {
    Fixture f{80, 24};
    f.focus(PipelineScreen::kVars);
    CHECK_THAT(f.h.frame(), ContainsSubstring("region speech"));
    f.focus(PipelineScreen::kProbe);
    f.h.send(ftxui::Event::Character('z'));
    const auto frame = f.h.frame();
    const auto box = f.screen->area("probe_time_plot");
    bool named = false;
    for (int y = box.y_min; y <= box.y_max && !named; ++y) named = row_in(frame, y, box.x_min, box.x_max).find("speech") != std::string::npos;
    CHECK(named);
}

TEST_CASE("review 8: names of own blocks are refused for variables and regions", "[tui-regions]") {
    Fixture f;
    REQUIRE(f.model->load_text("blocks", std::string{kGraph} + "block clean(part=0s..1s) {\n    in x\n    out y\n    node t = take(region=$part)\n    x -> t -> y\n}\n"));
    CHECK_FALSE(f.model->put_region("clean", "0s..1s"));
    CHECK_FALSE(f.model->rename_variable("lv", "clean"));
    CHECK_FALSE(f.model->add_variable("clean", "1"));
}

TEST_CASE("review 8: a region from a selection keeps millisecond bounds on a long recording", "[tui-regions]") {
    CHECK(region_text(1234.561, 1234.564) == "1234.561s..1234.564s");
    CHECK(region_text(0.5, 1.25) == "0.5s..1.25s");
}

TEST_CASE("review 8: Esc during a drag ends the selection", "[tui-regions]") {
    Fixture f;
    f.focus(PipelineScreen::kProbe);
    f.h.send(ftxui::Event::Character('+'));
    f.h.frame();
    const auto box = f.screen->area("probe_time_plot");
    const int y = (box.y_min + box.y_max) / 2;
    const int x0 = box.x_min + (box.x_max - box.x_min) / 2;
    ftxui::Mouse press;
    press.button = ftxui::Mouse::Left;
    press.motion = ftxui::Mouse::Pressed;
    press.control = true;
    press.x = x0;
    press.y = y;
    f.h.send(ftxui::Event::Mouse("", press));
    f.h.send(ftxui::Event::Escape);
    f.h.frame();
    const auto before = f.screen->plot_view("probe_time");
    REQUIRE(before);
    f.h.drag(x0, y, x0 - 10, y);
    f.h.frame();
    const auto after = f.screen->plot_view("probe_time");
    REQUIRE(after);
    CHECK(after->lo > before->lo);
}

TEST_CASE("review 8: a span belongs to its probe", "[tui-regions]") {
    Fixture f;
    REQUIRE(f.model->load_text("two", std::string{kGraph} + "probe a as \"a\"\n"));
    f.model->run(f.jobs);
    f.h.frame();
    f.focus(PipelineScreen::kProbe);
    const auto box = f.screen->area("probe_time_plot");
    const int y = (box.y_min + box.y_max) / 2;
    f.h.drag(box.x_min + (box.x_max - box.x_min) / 2, y, box.x_max - 2, y, true);
    f.h.send(ftxui::Event::ArrowDown);
    f.h.frame();
    f.answer = "other";
    f.h.send(ftxui::Event::Character('g'));
    REQUIRE(f.let("other"));
    CHECK(f.let("other")->value.starts_with("0s.."));
}

TEST_CASE("review 8: plus still adds a plain variable named region and S refuses a region", "[tui-regions]") {
    Fixture f;
    f.focus(PipelineScreen::kVars);
    f.answer = "region = 5";
    f.h.send(ftxui::Event::Character('+'));
    REQUIRE(f.let("region"));
    CHECK_FALSE(f.let("region")->region);
    f.h.send(ftxui::Event::ArrowUp);
    f.h.send(ftxui::Event::ArrowUp);
    f.h.send(ftxui::Event::ArrowDown);
    f.h.frame();
    f.answer = "";
    f.prompt.clear();
    f.h.send(ftxui::Event::Character('S'));
    CHECK(f.prompt.empty());
    CHECK_THAT(f.screen->notice(), ContainsSubstring("speech"));
}
