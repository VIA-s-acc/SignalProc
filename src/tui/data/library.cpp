#include "tui/data/library.hpp"

#include <fmt/format.h>

#include "i18n/i18n.hpp"
#include "learn/task.hpp"
#include "tui/data/learn_state.hpp"
#include "tui/shell/palette.hpp"
#include "tui/shell/screen.hpp"

namespace signals::tui {
namespace {

std::string shown(const std::filesystem::path& p) {
    const auto u = p.generic_u8string();
    return {reinterpret_cast<const char*>(u.data()), u.size()};
}

bool in_user_books(const std::filesystem::path& dir, const std::filesystem::path& root) {
    if (root.empty()) return false;
    std::error_code ec;
    auto a = std::filesystem::weakly_canonical(dir, ec), b = std::filesystem::weakly_canonical(root, ec);
    if (!a.has_filename()) a = a.parent_path();
    if (!b.has_filename()) b = b.parent_path();
    return a.parent_path() == b;
}

void forget_course_books(UiContext& ui) {
    for (const auto& id : ui.learn->take_course_books()) theory::forget_book(id);
}

}  // namespace

core::Result<OpenedBook> open_book(UiContext& ui, const std::filesystem::path& dir) {
    auto book = theory::load_book(dir);
    if (!book) return std::unexpected{book.error()};
    OpenedBook out{book->id, theory::lint_book(*book)};
    const bool user = in_user_books(dir, ui.user_books);
    theory::register_book(std::move(*book));
    if (ui.session && !user) ui.session->remember_book(dir);
    return out;
}

void close_book(UiContext& ui, std::string_view id) {
    const auto* book = theory::find_book(id);
    if (!book) return;
    if (ui.session) ui.session->forget_book(book->dir);
    theory::forget_book(id);
}

core::Result<std::filesystem::path> copy_to_user_books(UiContext& ui, std::string_view id) {
    const auto* book = theory::find_book(id);
    if (!book) return core::make_error(core::Errc::invalid_argument, std::string{id});
    if (ui.user_books.empty()) return core::make_error(core::Errc::io_error, tr("tui.books.no_user_dir"));
    const auto target = ui.user_books / std::filesystem::path{std::u8string{id.begin(), id.end()}};
    std::error_code ec;
    if (std::filesystem::exists(target, ec)) return core::make_error(core::Errc::io_error, fmt::format(fmt::runtime(tr("tui.books.exists")), fmt::arg("path", shown(target))));
    std::filesystem::create_directories(ui.user_books, ec);
    std::filesystem::copy(book->dir, target, std::filesystem::copy_options::recursive, ec);
    if (ec) return core::make_error(core::Errc::io_error, shown(target) + ": " + ec.message());
    const auto old = book->dir;
    auto copied = theory::load_book(target);
    if (!copied) return std::unexpected{copied.error()};
    theory::register_book(std::move(*copied));
    if (ui.session) ui.session->forget_book(old);
    return target;
}

std::vector<std::string> restore_books(UiContext& ui, std::span<const std::filesystem::path> extra) {
    std::vector<std::string> out;
    if (!ui.user_books.empty()) {
        const auto errors = theory::register_book_dirs(theory::book_dirs(ui.user_books));
        out.insert(out.end(), errors.begin(), errors.end());
    }
    if (ui.session)
        for (const auto& dir : ui.session->books()) {
            auto book = theory::load_book(dir);
            if (book) {
                theory::register_book(std::move(*book));
                continue;
            }
            out.push_back(fmt::format(fmt::runtime(tr("tui.books.dropped")), fmt::arg("error", book.error().message)));
            ui.session->forget_book(dir);
        }
    const auto errors = theory::register_book_dirs(extra);
    out.insert(out.end(), errors.begin(), errors.end());
    return out;
}

core::Result<std::vector<std::string>> open_course_dir(UiContext& ui, const std::filesystem::path& dir, bool remember) {
    if (!ui.learn) return core::make_error(core::Errc::unsupported, tr("tui.learn.unavailable"));
    auto files = learn::read_course_dir(dir);
    if (!files) return std::unexpected{files.error()};
    auto course = learn::load_course(*files);
    if (!course) return std::unexpected{course.error()};
    const auto book_dirs = learn::course_book_dirs(*course, dir);
    const auto id = learn::course_id(*course, dir);
    if (auto r = ui.learn->open_course(std::move(*course), id); !r) return std::unexpected{r.error()};
    forget_course_books(ui);
    std::vector<std::string> warnings, added;
    for (const auto& book_dir : book_dirs) {
        auto book = theory::load_book(book_dir);
        if (!book) {
            warnings.push_back(book.error().message);
            continue;
        }
        if (!theory::find_book(book->id)) added.push_back(book->id);
        theory::register_book(std::move(*book));
    }
    ui.learn->set_course_books(std::move(added));
    if (ui.session && remember) ui.session->set_course(dir);
    return warnings;
}

void open_builtin_course(UiContext& ui) {
    if (!ui.learn) return;
    ui.learn->open_builtin();
    forget_course_books(ui);
    if (ui.session) ui.session->set_course({});
    if (ui.notice) ui.notice(tr("tui.course.builtin"));
}

std::string book_title(std::string_view book) {
    if (book.empty()) return tr("tui.books.builtin");
    const auto* b = theory::find_book(book);
    return b ? b->title() : std::string{book};
}

void open_first_section(UiContext& ui, std::string_view book) {
    if (!ui.open_theory) return;
    for (const auto& s : theory::sections())
        if (s.book == book) {
            ui.open_theory({{TheoryLink::Kind::section, s.id}});
            return;
        }
}

void open_book_dir(UiContext& ui, const std::filesystem::path& dir) {
    auto opened = open_book(ui, dir);
    if (!opened) {
        if (ui.notice) ui.notice(opened.error().message);
        return;
    }
    const auto* book = theory::find_book(opened->id);
    if (!book) return;
    open_first_section(ui, opened->id);
    if (opened->issues.empty()) {
        if (ui.notice)
            ui.notice(fmt::format(fmt::runtime(tr("tui.books.opened")), fmt::arg("title", book->title()),
                                  fmt::arg("sections", tr_count("unit.section", static_cast<long long>(book->sections().size())))));
        return;
    }
    if (ui.notice) ui.notice(fmt::format(fmt::runtime(tr("tui.books.opened_issues")), fmt::arg("title", book->title()), fmt::arg("count", opened->issues.size())));
    if (!ui.choose) return;
    std::vector<Command> items;
    for (const auto& issue : opened->issues) {
        const auto where = shown(issue.file.lexically_relative(book->dir)) + ":" + std::to_string(issue.line);
        items.push_back({"book.issue." + std::to_string(items.size()), where + "  " + issue.message, [&ui, file = issue.file] {
                             if (ui.open_in_editor) ui.open_in_editor(file);
                         }});
    }
    ui.choose(fmt::format(fmt::runtime(tr("tui.books.issues")), fmt::arg("title", book->title()), fmt::arg("count", opened->issues.size())), std::move(items));
}

void ask_open_book(UiContext& ui) {
    if (!ui.ask_text) return;
    ui.ask_text(tr("tui.books.prompt"), {}, [&ui](std::string text) {
        if (!text.empty()) open_book_dir(ui, expand_path(std::move(text)));
    });
}

std::vector<Command> book_commands(UiContext& ui, std::string_view current) {
    std::vector<Command> out;
    const auto* book = current.empty() ? nullptr : theory::find_book(current);
    if (!book) return out;
    const auto id = book->id, title = book->title();
    out.push_back({"book.close", fmt::format(fmt::runtime(tr("tui.books.close")), fmt::arg("title", title)), [&ui, id, title] {
                       close_book(ui, id);
                       open_first_section(ui, {});
                       if (ui.notice) ui.notice(fmt::format(fmt::runtime(tr("tui.books.closed")), fmt::arg("title", title)));
                   }});
    if (!in_user_books(book->dir, ui.user_books))
        out.push_back({"book.copy", fmt::format(fmt::runtime(tr("tui.books.copy")), fmt::arg("title", title)), [&ui, id] {
                           auto r = copy_to_user_books(ui, id);
                           if (ui.notice) ui.notice(r ? fmt::format(fmt::runtime(tr("tui.books.copied")), fmt::arg("path", shown(*r))) : r.error().message);
                       }});
    return out;
}

void choose_book(UiContext& ui, std::string_view current) {
    if (!ui.choose) return;
    std::vector<Command> items;
    items.push_back({"book.builtin", tr("tui.books.builtin"), [&ui] { open_first_section(ui, {}); },
                     tr_count("unit.section", static_cast<long long>(theory::builtin_section_count()))});
    for (const auto& b : theory::books()) {
        const auto note = tr_count("unit.section", static_cast<long long>(b.sections().size())) + " · " + shown(b.dir);
        items.push_back({"book.pick." + b.id, b.title() + " · " + b.id, [&ui, id = b.id] { open_first_section(ui, id); }, note});
    }
    items.push_back({"book.open", tr("tui.cmd.book_open"), [&ui] { ask_open_book(ui); }});
    for (auto& c : book_commands(ui, current)) items.push_back(std::move(c));
    ui.choose(tr("tui.books.title"), std::move(items));
}

void ask_open_course(UiContext& ui) {
    if (!ui.ask_text || !ui.learn) return;
    ui.ask_text(tr("tui.course.prompt"), {}, [&ui](std::string text) {
        if (text.empty()) return;
        auto opened = open_course_dir(ui, expand_path(std::move(text)));
        if (!opened) {
            if (ui.notice) ui.notice(opened.error().message);
            return;
        }
        for (const auto& w : *opened)
            if (ui.warn) ui.warn(w);
        if (ui.notice)
            ui.notice(fmt::format(fmt::runtime(tr("tui.course.opened")), fmt::arg("title", ui.learn->course().title()),
                                  fmt::arg("tasks", tr_count("unit.task", static_cast<long long>(ui.learn->course().size())))));
        if (ui.navigate) ui.navigate("learn", {});
    });
}

}  // namespace signals::tui
