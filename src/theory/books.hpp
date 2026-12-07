#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "io/config_dir.hpp"
#include "theory/sections.hpp"

namespace signals::theory {

inline constexpr int kBookFormat = 1;

struct Book {
    std::string id, title_ru, title_en;
    std::filesystem::path dir;
    int format = kBookFormat;
    std::vector<Section> sections_ru, sections_en;

    std::string title() const;
    const std::vector<Section>& sections() const;
};

struct BookIssue {
    std::filesystem::path file;
    int line = 0;
    std::string message;
};

core::Result<Book> load_book(const std::filesystem::path& dir);
std::vector<BookIssue> lint_book(const Book& book);

void register_book(Book book);
void forget_book(std::string_view id);
std::span<const Book> books();
const Book* find_book(std::string_view id);
std::size_t books_version();

std::optional<std::filesystem::path> user_books_dir(const io::EnvLookup& env);
std::vector<std::filesystem::path> book_dirs(const std::filesystem::path& root);
std::vector<std::string> register_book_dirs(std::span<const std::filesystem::path> dirs);
std::vector<std::string> register_user_books(const io::EnvLookup& env);

class BooksScope {
public:
    BooksScope();
    ~BooksScope();
    BooksScope(const BooksScope&) = delete;
    BooksScope& operator=(const BooksScope&) = delete;

private:
    std::vector<Book> saved_;
};

}  // namespace signals::theory
