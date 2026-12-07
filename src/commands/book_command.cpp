#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include <CLI/CLI.hpp>
#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "commands/command.hpp"
#include "i18n/i18n.hpp"
#include "io/config_dir.hpp"
#include "theory/books.hpp"
#include "theory/sections.hpp"

namespace signals::cli {
namespace {

template <class... Args>
std::string say(std::string_view key, Args&&... args) {
    return fmt::format(fmt::runtime(tr(key)), std::forward<Args>(args)...);
}

std::string shown(const std::filesystem::path& p) {
    const auto u = p.generic_u8string();
    return {reinterpret_cast<const char*>(u.data()), u.size()};
}

std::filesystem::path from_utf8(const std::string& text) { return std::filesystem::path{std::u8string{text.begin(), text.end()}}; }

class BookCommand final : public Command {
public:
    explicit BookCommand(CLI::App& app) : root_{app.add_subcommand("book", tr("cli.book.description"))} {
        root_->require_subcommand(1);
        root_->add_option("--book", extra_, tr("cli.book.extra"))->allow_extra_args(false);
        lint_ = root_->add_subcommand("lint", tr("cli.book.lint"));
        lint_->add_option("dir", dir_, tr("cli.book.dir"))->required();
        lint_->fallthrough();
        list_ = root_->add_subcommand("list", tr("cli.book.list"));
        list_->add_flag("--json", json_, tr("cli.json.description"));
        list_->fallthrough();
        show_ = root_->add_subcommand("show", tr("cli.book.show"));
        show_->add_option("section", section_, tr("cli.book.section"))->required();
        show_->add_flag("--json", json_, tr("cli.json.description"));
        show_->fallthrough();
    }

    bool parsed() const override { return root_->parsed(); }

    int run(std::ostream& out, std::ostream& err) override {
        const theory::BooksScope scope;
        for (const auto& e : theory::register_user_books(io::process_env())) err << e << '\n';
        std::vector<std::filesystem::path> extra;
        for (const auto& b : extra_) extra.push_back(from_utf8(b));
        bool broken = false;
        for (const auto& e : theory::register_book_dirs(extra)) {
            err << e << '\n';
            broken = true;
        }
        if (lint_->parsed()) return lint(out, err);
        if (list_->parsed()) return list(out);
        if (broken) return 1;
        return show(out, err);
    }

private:
    int lint(std::ostream& out, std::ostream& err) const {
        auto book = theory::load_book(from_utf8(dir_));
        if (!book) {
            err << book.error().message << '\n';
            return 1;
        }
        const auto issues = theory::lint_book(*book);
        for (const auto& i : issues) out << shown(i.file) << ":" << i.line << ": " << i.message << '\n';
        const auto sections = tr_count("unit.section", static_cast<long long>(book->sections().size()));
        if (issues.empty()) out << say("cli.book.lint_ok", fmt::arg("id", book->id), fmt::arg("sections", sections)) << '\n';
        else out << say("cli.book.lint_bad", fmt::arg("id", book->id), fmt::arg("issues", issues.size())) << '\n';
        return issues.empty() ? 0 : 1;
    }

    int list(std::ostream& out) const {
        if (json_) {
            auto j = nlohmann::json::array();
            for (const auto& b : theory::books())
                j.push_back({{"id", b.id}, {"title", b.title()}, {"format", b.format}, {"dir", shown(b.dir)}, {"sections", b.sections().size()}});
            out << j.dump(2) << '\n';
            return 0;
        }
        if (theory::books().empty()) {
            const auto root = theory::user_books_dir(io::process_env());
            out << say("cli.book.none", fmt::arg("dir", root ? shown(*root) : std::string{"~/.config/signals/books"})) << '\n';
            return 0;
        }
        for (const auto& b : theory::books())
            out << fmt::format("{}  {}  {}  {}\n", b.id, b.title(), tr_count("unit.section", static_cast<long long>(b.sections().size())), shown(b.dir));
        return 0;
    }

    int show(std::ostream& out, std::ostream& err) const {
        const auto* s = theory::find_section(section_);
        if (!s) {
            err << say("cli.book.no_section", fmt::arg("id", section_)) << '\n';
            return 2;
        }
        auto body = std::string{theory::own_body(*s)};
        body.erase(0, std::min(body.size(), body.find_first_not_of('\n')));
        if (json_) {
            out << nlohmann::json{{"id", s->id}, {"book", s->book}, {"number", s->number}, {"title", s->title}, {"body", body}}.dump(2) << '\n';
            return 0;
        }
        out << (s->number.empty() ? std::string{} : s->number + " ") << s->title << "  {#" << s->id << "}\n";
        if (const auto* b = theory::find_book(s->book)) out << b->title() << "\n";
        out << '\n' << body;
        if (!body.ends_with('\n')) out << '\n';
        return 0;
    }

    CLI::App* root_;
    CLI::App *lint_, *list_, *show_;
    std::vector<std::string> extra_;
    std::string dir_, section_;
    bool json_ = false;
};

}  // namespace

void add_book_commands(CLI::App& app, Commands& commands) { commands.push_back(std::make_unique<BookCommand>(app)); }

}  // namespace signals::cli
