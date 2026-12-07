#pragma once

#include <array>
#include <filesystem>
#include <functional>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ftxui/component/event.hpp>
#include <ftxui/component/mouse.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/box.hpp>

#include "tui/data/pyramid.hpp"
#include "tui/screens/pipeline_canvas.hpp"
#include "tui/screens/pipeline_model.hpp"
#include "tui/shell/layout.hpp"
#include "tui/shell/panel.hpp"
#include "tui/shell/plot_zoom.hpp"
#include "tui/shell/screen.hpp"
#include "tui/widgets/scroll.hpp"

namespace signals::tui {

class PipelineScreen final : public TabScreen {
public:
    PipelineScreen(UiContext& ui, std::shared_ptr<PipelineModel> model, std::function<std::optional<std::filesystem::path>()> current_file = {});

    std::string tab_label() const override;
    std::vector<Hint> hints() const override;
    std::vector<HintGroup> mode_hints() const override;
    void set_breakpoint(Breakpoint b) override { breakpoint_ = b; }
    bool capturing_text() const override { return adding_; }
    std::optional<TheoryLink> theory_link() const override;
    void publish(theory::LiveValues& v) const override;
    std::vector<Command> commands() override;
    std::string context() const override;
    void open_with(const NavArgs& args) override;

    ftxui::Element OnRender() override;
    bool OnEvent(ftxui::Event e) override;

    ftxui::Box area(std::string_view id) const;
    std::optional<std::string> explain_at(int x, int y) const override;
    std::optional<Axis> plot_view(std::string_view id) const;
    int graph_zoom() const { return graph_zoom_; }
    std::vector<MenuItem> context_menu(int x, int y) override;
    std::vector<PlotExport> plot_exports() override { return probe_zoom_.exports(); }
    const std::string& notice() const { return notice_; }
    std::pair<int, int> view_offset() const { return {ox_, oy_}; }

    enum Panel { kGraph, kProbe, kInspector, kVars, kRun, kText, panel_count };
    Panel focused_panel() const { return focus_; }

private:
    ftxui::Element frame_panel(Panel p, ftxui::Element body, std::vector<Chip> chips, std::string title);
    ftxui::Element toolbar() const;
    ftxui::Element graph_panel(int width, int height);
    ftxui::Element inspector_panel(int width, int height);
    std::vector<std::string> param_values(const pipeline::BlockType& type, const pipeline::ParamSpec& spec) const;
    void add_block(const std::string& type);
    void open_example(std::string_view name, std::string_view text);
    void open_examples();
    ftxui::Element add_panel(int width, int height);
    bool on_add_key(const ftxui::Event& e);
    bool on_inspector_key(const ftxui::Event& e);
    ftxui::Element vars_panel(int width, int height);
    std::vector<Hint> vars_hints() const;
    std::vector<Hint> add_hints() const;
    int vars_height() const;
    bool on_vars_key(const ftxui::Event& e);
    void ask_new_variable(std::string initial = {});
    void ask_rename_variable();
    void ask_region();
    void ask_mark(std::optional<double> at);
    void add_mark_line(std::string_view line);
    std::optional<std::pair<double, double>> probe_range() const;
    void clear_span();
    std::optional<double> probe_time_at(int x, int y) const;
    void sweep_variable();
    std::vector<std::string> marked_nodes() const;
    std::string graph_title() const;
    std::vector<Command> add_entries() const;
    void own_block_about(const pipeline::BlockDef& def, const pipeline::PipelineDoc& doc, int width, std::vector<std::string>& about, std::vector<std::string>& ports) const;
    void load_library();
    void check_library();
    void save_to_library();
    void update_from_library();
    static constexpr std::string_view kLibraryPrefix = "\x1flib:";
    std::vector<pipeline::BlockDef> library_;
    void toggle_mark();
    void ask_collapse();
    void expand_selected();
    void enter_selected();
    void edit_param(int step);
    void report(const core::Result<void>& r);
    void file_result(const core::Result<void>& r);
    void show_migration_notes();
    const pipeline::GraphNode* selected_node() const;
    ftxui::Element run_panel(int width, int height);
    ftxui::Element probe_panel(int width, int height);
    void refresh_probe(const RunView& run);
    ftxui::Element probe_values(const core::AudioBuffer& audio, int width, int height);
    void name_probe();
    void start_sweep();
    void copy_probe();
    void toggle_compare();
    void refresh_compare(const RunView& run);
    void save_probe();
    void export_python();
    void take_python_result();
    void duplicate_selected();
    void ask_sweep_values(const std::string& target, const pipeline::ParamSpec& spec, const std::string& current);
    void choose_sweep_measure(pipeline::SweepAxis axis);
    bool has_sweep() const;
    ftxui::Element sweep_body(const SweepView& sweep, int width, int rows);
    void sync_stacked();
    ftxui::Element probe_time(int width, int rows);
    ftxui::Element channel_legend(std::size_t channels, int width, bool keys) const;
    void play(bool input);
    std::optional<double> playhead() const;
    ftxui::Element text_panel(int width, int height);
    void follow_selection();
    void clamp_view();
    void set_graph_zoom(int zoom, std::optional<std::pair<int, int>> anchor);
    void move_selection(int dx, int dy);
    void cycle_wires();
    bool on_mouse(const ftxui::Mouse& m);
    std::optional<std::pair<int, int>> to_picture(int x, int y) const;

    UiContext& ui_;
    std::shared_ptr<PipelineModel> model_;
    PanelLayout layout_;
    Breakpoint breakpoint_ = Breakpoint::primary;
    Panel focus_ = kGraph;
    std::optional<Panel> maximized_;
    std::array<ftxui::Box, panel_count> panel_boxes_{};
    ftxui::Box graph_box_{};
    GraphPicture picture_;
    int ox_ = 0, oy_ = 0, view_w_ = 0, view_h_ = 0;
    bool follow_ = false;
    std::string anchor_;
    struct Drag {
        enum class Kind { none, wire, pan } kind = Kind::none;
        PortHit from;
        int last_x = 0, last_y = 0;
        ftxui::Box box{};
    } drag_;
    std::string notice_;
    struct PythonResult {
        std::mutex mutex;
        std::optional<std::string> message;
    };
    std::shared_ptr<PythonResult> python_result_ = std::make_shared<PythonResult>();
    std::vector<std::pair<std::string, ftxui::Box>> add_rows_;
    Scroll text_scroll_, run_scroll_, add_scroll_, inspector_scroll_, probe_text_scroll_, vars_scroll_;
    std::vector<ftxui::Box> var_boxes_;
    std::size_t var_ = 0, var_follow_ = static_cast<std::size_t>(-1);
    std::vector<ftxui::Box> probe_chip_boxes_;
    std::array<ftxui::Box, 3> probe_view_boxes_{};
    std::vector<ftxui::Box> param_boxes_;
    std::string param_follow_;
    PlotZoom probe_zoom_;
    std::optional<std::pair<double, double>> probe_span_;
    bool spanning_ = false;
    std::string span_probe_;
    int graph_zoom_ = kGraphZoomDefault;
    std::string text_follow_;
    std::size_t add_follow_ = static_cast<std::size_t>(-1);
    std::function<std::optional<std::filesystem::path>()> current_file_;
    bool seeded_ = false;
    struct ProbeData {
        std::uint64_t run = 0;
        std::string name;
        std::shared_ptr<std::vector<std::vector<float>>> samples;
        std::vector<std::unique_ptr<MinMaxPyramid>> pyramids;
        std::vector<double> freqs;
        std::vector<std::vector<double>> db;
        double rate = 0;
        std::size_t frames = 0;
    } probe_, other_;
    std::optional<std::string> compare_;
    std::string compare_stats_, compare_correlation_, compare_key_;
    std::size_t probe_index_ = 0;
    enum class ProbeView { time, spectrum, values } probe_view_ = ProbeView::time;
    bool last_input_ = false, stacked_ = false;
    int value_digits_ = 6;
    bool scientific_ = false;
    bool adding_ = false;
    std::optional<pipeline::PortRef> connecting_;
    std::string query_;
    std::size_t pick_ = 0, param_ = 0;
};

TheoryLink pipeline_theory_link(std::string_view block, std::string title);

std::shared_ptr<TabScreen> make_pipeline_screen(UiContext& ui, std::shared_ptr<PipelineModel> model,
                                                std::function<std::optional<std::filesystem::path>()> current_file = {});

}  // namespace signals::tui
