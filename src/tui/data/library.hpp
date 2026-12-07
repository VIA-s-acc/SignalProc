#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "theory/books.hpp"

namespace signals::tui {

struct UiContext;
struct Command;

struct OpenedBook {
    std::string id;
    std::vector<theory::BookIssue> issues;
};

core::Result<OpenedBook> open_book(UiContext& ui, const std::filesystem::path& dir);
void close_book(UiContext& ui, std::string_view id);
core::Result<std::filesystem::path> copy_to_user_books(UiContext& ui, std::string_view id);
std::vector<std::string> restore_books(UiContext& ui, std::span<const std::filesystem::path> extra);

core::Result<std::vector<std::string>> open_course_dir(UiContext& ui, const std::filesystem::path& dir, bool remember = true);
void open_builtin_course(UiContext& ui);

void open_book_dir(UiContext& ui, const std::filesystem::path& dir);
void ask_open_book(UiContext& ui);
void choose_book(UiContext& ui, std::string_view current);
std::vector<Command> book_commands(UiContext& ui, std::string_view current);
void open_first_section(UiContext& ui, std::string_view book);
void ask_open_course(UiContext& ui);
std::string book_title(std::string_view book);

}  // namespace signals::tui
