#include "tui/app_screens.hpp"

#include "tui/screens/pipeline_screen.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include "core/bank.hpp"
#include "i18n/i18n.hpp"
#include "tui/data/user_filters.hpp"
#include "tui/screens/decomposition_screen.hpp"
#include "tui/screens/designer_screen.hpp"
#include "tui/screens/diagram_screen.hpp"
#include "tui/screens/explain_screen.hpp"
#include "tui/screens/filters_screen.hpp"
#include "tui/screens/learn_screen.hpp"
#include "tui/screens/matrix_screen.hpp"
#include "tui/screens/processing_screen.hpp"
#include "tui/screens/resample_screen.hpp"
#include "tui/screens/tempo_screen.hpp"
#include "tui/screens/signal_screen.hpp"
#include "tui/screens/spectrum_screen.hpp"
#include "tui/screens/theory_screen.hpp"
#include "tui/shell/shell.hpp"
#include "tui/shell/subtabs.hpp"

namespace signals::tui {

AppModels make_app_models() {
    AppModels m;
    m.signal = std::make_shared<SignalModel>();
    m.spectrum = std::make_shared<SpectrumModel>(m.signal);
    m.processing = std::make_shared<ProcessingModel>(m.signal);
    m.comparison = std::make_shared<ComparisonSet>();
    for (auto role : {FilterRole::h0, FilterRole::h1}) (void)m.comparison->add({FilterRef::Kind::bank, "db2", role});
    m.designer = std::make_shared<DesignerModel>();
    m.decomposition = std::make_shared<DecompositionModel>(m.signal);
    m.matrix = std::make_shared<MatrixModel>();
    m.theory = std::make_shared<TheoryNavigator>();
    m.pipeline = std::make_shared<PipelineModel>();
    m.learn = std::make_shared<LearnState>(learn::builtin_course(), std::filesystem::path{}, m.pipeline);
    return m;
}

std::vector<std::shared_ptr<TabScreen>> make_app_screens(UiContext& ui, AppModels& models) {
    ui.learn = models.learn;
    if (models.pipeline && models.learn)
        models.pipeline->finish_listener = [learn = std::weak_ptr<LearnState>{models.learn}, &ui](const FinishedRun& f) {
            if (auto state = learn.lock()) state->on_run_finished(f, ui);
        };
    auto screens = placeholder_screens(ui);
    screens[0] = make_signal_screen(ui, models.signal);
    screens[1] = make_subtabs(tr("tui.tab.spectrum"),
                              {{tr("tui.sub.spectrogram"), make_spectrum_screen(ui, models.spectrum)}, {tr("tui.sub.resample"), make_resample_screen(ui, models.signal)}, {tr("tui.sub.tempo"), make_tempo_screen(ui, models.signal)}},
                              0, SubTabKeys{'{', '}'});
    screens[2] = make_filters_screen(ui, models.comparison);
    if (ui.jobs) models.designer->set_p(3, *ui.jobs);
    screens[3] = make_subtabs(tr("tui.tab.bank"), {{tr("tui.sub.designer"), make_designer_screen(ui, models.designer)},
                                                  {tr("tui.sub.diagram"), make_diagram_screen(ui, models.designer, models.signal)}});
    screens[4] = make_decomposition_screen(ui, models.decomposition);
    screens[5] = make_matrix_screen(ui, models.matrix);
    screens[6] = make_processing_screen(ui, models.processing);
    screens[7] = make_pipeline_screen(ui, models.pipeline, [signal = models.signal]() -> std::optional<std::filesystem::path> {
        const auto d = signal->data();
        return d ? std::optional{d->path} : std::nullopt;
    });
    ui.region_names = [pipeline = models.pipeline] {
        std::vector<std::string> names;
        for (const auto& l : pipeline->doc().lets)
            if (l.region) names.push_back(l.name);
        return names;
    };
    ui.put_region = [pipeline = models.pipeline](std::string name, std::string value) -> core::Result<std::string> {
        if (pipeline->doc().nodes.empty()) return core::make_error(core::Errc::invalid_argument, tr("tui.region.no_graph"));
        const auto added = pipeline->put_region(name, value);
        if (!added) return std::unexpected{added.error()};
        return fmt::format(fmt::runtime(tr(*added ? "tui.region.added" : "tui.region.updated")), fmt::arg("name", name), fmt::arg("region", value),
                           fmt::arg("graph", pipeline->doc().name));
    };
    ui.open_theory = [nav = models.theory, &ui](TheoryPage page) {
        const bool card = page.link.kind == TheoryLink::Kind::card;
        nav->open(std::move(page));
        if (ui.navigate) ui.navigate(card ? "under_the_hood" : "tutorial", {});
    };
    auto user_bank = [] {
        const auto banks = user_banks();
        if (banks.empty()) return std::optional<core::FilterBank>{};
        auto bank = core::make_bank<double>(banks.back().name, banks.back().h0, banks.back().f0, 1e-9);
        return bank ? std::optional<core::FilterBank>{std::move(*bank)} : std::nullopt;
    };
    screens[8] = make_subtabs(tr("tui.tab.theory"),
                              {{tr("tui.sub.explain"), make_explain_screen(ui, user_bank)},
                               {tr("tui.sub.under_the_hood"), make_theory_screen(ui, models.theory, TheoryScreen::Mode::under_the_hood)},
                               {tr("tui.sub.tutorial"), make_theory_screen(ui, models.theory, TheoryScreen::Mode::tutorial)},
                               {tr("tui.sub.tasks"), make_learn_screen(ui)}});
    return screens;
}

}  // namespace signals::tui
