#include "tui/data/learn_state.hpp"

#include <fstream>
#include <sstream>
#include <utility>

#include "core/version.hpp"
#include <fmt/format.h>
#include "i18n/i18n.hpp"
#include "io/temp_file.hpp"
#include "learn/report.hpp"
#include "pipeline/sig.hpp"
#include "tui/screens/pipeline_model.hpp"
#include "tui/shell/screen.hpp"

namespace signals::tui {

namespace {

std::optional<std::string> read_file(const std::filesystem::path& p) {
    std::ifstream in{p, std::ios::binary};
    if (!in) return std::nullopt;
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

}  // namespace

LearnState::LearnState(const learn::Course& course, std::filesystem::path config_dir, std::shared_ptr<PipelineModel> pipeline)
    : course_{std::shared_ptr<const learn::Course>{&course, [](const learn::Course*) {}}}, base_{std::move(config_dir)}, pipeline_{std::move(pipeline)} {
    if (base_.empty()) {
        memory_ = true;
        base_ = std::filesystem::temp_directory_path() / ("signals-learn-" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
    }
    dir_ = base_;
    if (memory_) return;
    auto loaded = learn::load_progress(learn::progress_path(dir_));
    progress_ = std::move(loaded.progress);
    warning_ = std::move(loaded.warning);
}

std::size_t LearnState::generation() const {
    std::lock_guard lock{mutex_};
    return generation_;
}

void LearnState::switch_locked(std::shared_ptr<const learn::Course> course, std::string id) {
    if (cancel_) cancel_->cancel();
    checking_ = false;
    course_ = std::move(course);
    course_id_ = std::move(id);
    ++generation_;
    dir_ = learn::course_data_dir(base_, course_id_);
    last_.reset();
    message_.reset();
    warning_.reset();
    progress_ = {};
    if (memory_) return;
    auto loaded = learn::load_progress(learn::progress_path(dir_));
    progress_ = std::move(loaded.progress);
    warning_ = std::move(loaded.warning);
}

core::Result<void> LearnState::open_course(learn::Course course, std::string id) {
    if (id.empty() || id == "." || id == ".." || id.find_first_of("/\\:") != std::string::npos)
        return core::make_error(core::Errc::invalid_argument, fmt::format(fmt::runtime(tr("learn.error.course_id")), fmt::arg("id", id)));
    std::lock_guard lock{mutex_};
    switch_locked(std::make_shared<const learn::Course>(std::move(course)), std::move(id));
    return {};
}

void LearnState::set_course_books(std::vector<std::string> ids) {
    std::lock_guard lock{mutex_};
    course_books_ = std::move(ids);
}

std::vector<std::string> LearnState::take_course_books() {
    std::lock_guard lock{mutex_};
    return std::exchange(course_books_, {});
}

void LearnState::open_builtin() {
    std::lock_guard lock{mutex_};
    switch_locked(std::shared_ptr<const learn::Course>{&learn::builtin_course(), [](const learn::Course*) {}}, {});
}

LearnView LearnState::view() const {
    std::lock_guard lock{mutex_};
    return {progress_, last_, checking_, warning_, message_};
}

const learn::Task* LearnState::active_task() const {
    std::lock_guard lock{mutex_};
    return course_->find(progress_.active);
}

int LearnState::variant() const {
    std::lock_guard lock{mutex_};
    return progress_.variant;
}

void LearnState::save_locked() {
    if (memory_) return;
    if (auto r = learn::save_progress(learn::progress_path(dir_), progress_); !r) message_ = r.error().message;
}

void LearnState::select(std::string_view id) {
    std::lock_guard lock{mutex_};
    if (progress_.active != id) last_.reset();
    progress_.active = std::string{id};
    message_.reset();
    save_locked();
}

void LearnState::start(UiContext& ui) {
    const auto* t = active_task();
    if (!t) return;
    if (t->start_sig.empty()) {
        if (ui.navigate) ui.navigate(t->open, {});
        return;
    }
    const auto work = learn::work_path(dir_, t->id, variant());
    std::error_code ec;
    if (!std::filesystem::exists(work, ec)) {
        std::filesystem::create_directories(work.parent_path(), ec);
        if (auto r = io::write_file_atomic(work, learn::start_graph(*t, variant())); !r) {
            std::lock_guard lock{mutex_};
            message_ = r.error().message;
            return;
        }
    }
    if (ui.open_graph) ui.open_graph(work);
}

void LearnState::check(UiContext& ui) {
    const auto* t = active_task();
    if (!t) return;
    if (t->kind == learn::TaskKind::answer) {
        std::lock_guard lock{mutex_};
        message_ = tr("tui.learn.type_answer");
        return;
    }
    const auto work = learn::work_path(dir_, t->id, variant());
    learn::Submission s;
    s.base_dir = work.parent_path();
    if (pipeline_ && pipeline_->path() && *pipeline_->path() == work) s.sig = pipeline::write_sig(pipeline_->doc());
    else if (auto text = read_file(work)) s.sig = std::move(*text);
    if (!s.sig) {
        std::lock_guard lock{mutex_};
        message_ = tr("tui.learn.start_first");
        return;
    }
    run_check(ui, *t, std::move(s), {});
}

void LearnState::submit_answer(UiContext& ui, std::string text) {
    const auto* t = active_task();
    if (!t || t->kind != learn::TaskKind::answer) return;
    learn::Submission s;
    s.answer = text;
    run_check(ui, *t, std::move(s), std::move(text));
}

void LearnState::on_run_finished(const FinishedRun& run, UiContext& ui) {
    std::shared_ptr<const learn::Course> course;
    const learn::Task* t = nullptr;
    std::size_t generation = 0;
    std::filesystem::path work;
    {
        std::lock_guard lock{mutex_};
        course = course_;
        t = course->find(progress_.active);
        if (!t || t->kind != learn::TaskKind::graph) return;
        generation = generation_;
        work = learn::work_path(dir_, t->id, progress_.variant);
    }
    if (!run.ok || !run.path || *run.path != work) return;
    learn::Submission s;
    s.sig = run.sig;
    s.base_dir = run.path->parent_path();
    run_check(ui, *t, std::move(s), {}, generation);
}

void LearnState::run_check(UiContext& ui, const learn::Task& task, learn::Submission s, std::string answer, std::optional<std::size_t> expected) {
    std::shared_ptr<core::CancelToken> token;
    std::shared_ptr<const learn::Course> course;
    std::size_t generation = 0;
    int variant = 1;
    {
        std::lock_guard lock{mutex_};
        if (checking_ || (expected && *expected != generation_)) return;
        checking_ = true;
        message_.reset();
        token = cancel_ = std::make_shared<core::CancelToken>();
        variant = progress_.variant;
        course = course_;
        generation = generation_;
    }
    auto work = [this, id = task.id, course, generation, s = std::move(s), answer = std::move(answer), token, variant] {
        const auto* found = course->find(id);
        auto r = found ? learn::check_task(*found, variant, s, *token) : core::Result<learn::CheckResult>{core::make_error(core::Errc::invalid_argument, id)};
        std::lock_guard lock{mutex_};
        if (generation != generation_) return;
        checking_ = false;
        if (!r) {
            message_ = r.error().code == core::Errc::cancelled ? tr("tui.learn.cancelled") : r.error().message;
            return;
        }
        if (progress_.active == id && progress_.variant == variant) last_ = *r;
        learn::record_check(progress_, id, *r, answer, learn::now_text(), variant);
        if (r->passed && s.sig) {
            const auto keep = learn::solution_path(dir_, id);
            std::error_code ec;
            std::filesystem::create_directories(keep.parent_path(), ec);
            (void)io::write_file_atomic(keep, learn::in_current_format(*s.sig));
        }
        save_locked();
    };
    if (!ui.jobs) {
        work();
        return;
    }
    ui.jobs->submit(tr("tui.learn.job"), {tr("tui.learn.job")}, [work = std::move(work)](JobContext& ctx) mutable {
        ctx.begin(0);
        work();
        ctx.finish();
    });
}

bool LearnState::next_hint() {
    std::lock_guard lock{mutex_};
    const auto* t = course_->find(progress_.active);
    if (!t) return false;
    auto& tp = progress_.tasks[t->id];
    if (static_cast<std::size_t>(tp.hints) >= t->text().hints.size()) return false;
    ++tp.hints;
    save_locked();
    return true;
}

void LearnState::reveal() {
    std::lock_guard lock{mutex_};
    if (progress_.active.empty()) return;
    learn::reveal(progress_, progress_.active);
    save_locked();
}

void LearnState::cancel() {
    std::lock_guard lock{mutex_};
    if (cancel_) cancel_->cancel();
}

void LearnState::set_variant(int v) {
    std::lock_guard lock{mutex_};
    progress_.variant = v;
    last_.reset();
    save_locked();
}

void LearnState::set_student(std::string name) {
    std::lock_guard lock{mutex_};
    progress_.student = std::move(name);
    save_locked();
}

void LearnState::clear_message() {
    std::lock_guard lock{mutex_};
    message_.reset();
    warning_.reset();
}

core::Result<std::filesystem::path> LearnState::write_report(const std::filesystem::path& out) const {
    learn::Progress p;
    {
        std::lock_guard lock{mutex_};
        p = progress_;
    }
    std::shared_ptr<const learn::Course> course;
    {
        std::lock_guard lock{mutex_};
        course = course_;
    }
    const auto text = learn::progress_report(*course, p, core::version(), learn::now_text().substr(0, 10),
                                             [this](std::string_view id) { return read_file(learn::solution_path(dir_, id)); });
    if (auto r = io::write_file_atomic(out, text); !r) return std::unexpected{r.error()};
    return out;
}

}  // namespace signals::tui
