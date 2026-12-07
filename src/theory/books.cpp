#include "theory/books.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <utility>

#include <fmt/format.h>
#include <toml++/toml.hpp>

#include "i18n/i18n.hpp"
#include "theory/cards.hpp"
#include "theory/latex.hpp"
#include "theory/markdown.hpp"

namespace signals::theory {
namespace {

template <class... Args>
std::string say(std::string_view key, Args&&... args) {
    return fmt::format(fmt::runtime(tr(key)), std::forward<Args>(args)...);
}

std::string shown(const std::filesystem::path& p) {
    const auto u = p.generic_u8string();
    return {reinterpret_cast<const char*>(u.data()), u.size()};
}

std::vector<Book>& registry() {
    static std::vector<Book> all;
    return all;
}

std::size_t& version_counter() {
    static std::size_t v = 0;
    return v;
}

bool valid_id(std::string_view id) {
    if (id.empty() || id == "card" || id == "view" || id == "task" || id == "source") return false;
    for (const char c : id)
        if (c == ':' || c == '{' || c == '}' || c == '#' || c == '/' || c == '\\' || c == '(' || c == ')' || std::isspace(static_cast<unsigned char>(c)))
            return false;
    return true;
}

std::optional<std::string> read_text(const std::filesystem::path& p) {
    std::ifstream in{p, std::ios::binary};
    if (!in) return std::nullopt;
    std::ostringstream s;
    s << in.rdbuf();
    auto text = s.str();
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    std::erase(text, '\r');
    return text;
}

struct SourceFile {
    std::filesystem::path path;
    std::string text;
};

bool numbered_part(const std::string& name, std::string_view suffix) {
    if (!name.ends_with(suffix) || name.size() <= suffix.size()) return false;
    std::size_t digits = 0;
    while (digits < name.size() && std::isdigit(static_cast<unsigned char>(name[digits]))) ++digits;
    return digits > 0 && digits < name.size() && name[digits] == '-';
}

std::vector<SourceFile> language_files(const std::filesystem::path& dir, std::string_view lang) {
    std::vector<SourceFile> out;
    const auto main = std::string{lang} + ".md";
    if (auto text = read_text(dir / main)) out.push_back({dir / main, std::move(*text)});
    const auto suffix = "." + std::string{lang} + ".md";
    std::vector<std::filesystem::path> parts;
    std::error_code ec;
    for (auto it = std::filesystem::directory_iterator{dir, ec}; !ec && it != std::filesystem::directory_iterator{}; it.increment(ec))
        if (it->is_regular_file() && numbered_part(shown(it->path().filename()), suffix)) parts.push_back(it->path());
    std::ranges::sort(parts);
    for (const auto& p : parts)
        if (auto text = read_text(p)) out.push_back({p, std::move(*text)});
    return out;
}

bool fence_line(std::string_view line) {
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
    return line.starts_with("```");
}

int heading_level(std::string_view line) {
    int level = 0;
    while (level < static_cast<int>(line.size()) && line[static_cast<std::size_t>(level)] == '#') ++level;
    if (level == 0 || level > 6 || static_cast<std::size_t>(level) >= line.size() || line[static_cast<std::size_t>(level)] != ' ') return 0;
    return level;
}

std::optional<std::string> heading_id(std::string_view line) {
    if (heading_level(line) == 0) return std::nullopt;
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    if (!line.ends_with('}')) return std::nullopt;
    const auto open = line.rfind("{#");
    if (open == std::string_view::npos) return std::nullopt;
    return std::string{line.substr(open + 2, line.size() - open - 3)};
}

template <class F>
void for_text_lines(std::string_view text, F&& visit) {
    bool fence = false;
    int number = 0;
    while (!text.empty() || number == 0) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        ++number;
        if (fence_line(line)) fence = !fence;
        else if (!fence) visit(line, number);
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
}

struct Ref {
    std::size_t at = 0, length = 0;
    std::string target;
    bool brace = false;
};

std::vector<Ref> line_refs(std::string_view line) {
    std::vector<Ref> out;
    for (std::size_t i = 0; i < line.size();) {
        if (line[i] == '`') {
            const auto close = line.find('`', i + 1);
            i = close == std::string_view::npos ? line.size() : close + 1;
            continue;
        }
        if (line.compare(i, 2, "{#") == 0) {
            const auto close = line.find('}', i + 2);
            if (close == std::string_view::npos) break;
            out.push_back({i, close + 1 - i, std::string{line.substr(i + 2, close - i - 2)}, true});
            i = close + 1;
            continue;
        }
        if (line.compare(i, 2, "](") == 0) {
            const auto close = line.find(')', i + 2);
            if (close == std::string_view::npos) break;
            out.push_back({i, close + 1 - i, std::string{line.substr(i + 2, close - i - 2)}, false});
            i = close + 1;
            continue;
        }
        ++i;
    }
    return out;
}

std::string qualified(std::string_view book, const std::string& id) { return std::string{book} + ":" + id; }

std::string qualify_refs(std::string_view text, std::string_view book, const std::set<std::string>& own) {
    std::string out;
    out.reserve(text.size() + text.size() / 16);
    bool fence = false;
    while (true) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        if (fence_line(line)) fence = !fence;
        if (fence || fence_line(line)) {
            out += line;
        } else {
            std::size_t copied = 0;
            for (const auto& r : line_refs(line)) {
                const bool section = r.brace || r.target.starts_with("#");
                auto id = r.brace ? r.target : r.target.substr(section ? 1 : 0);
                if (!section || id.find(':') != std::string::npos || !own.contains(id)) continue;
                out += line.substr(copied, r.at - copied);
                out += r.brace ? "{#" + qualified(book, id) + "}" : "](#" + qualified(book, id) + ")";
                copied = r.at + r.length;
            }
            out += line.substr(copied);
        }
        if (end == std::string_view::npos) break;
        out += '\n';
        text.remove_prefix(end + 1);
    }
    return out;
}

std::set<std::string> own_ids(const std::vector<SourceFile>& files) {
    std::set<std::string> out;
    for (const auto& f : files)
        for_text_lines(f.text, [&](std::string_view line, int) {
            if (auto id = heading_id(line); id && !id->empty() && id->find(':') == std::string::npos) out.insert(*id);
        });
    return out;
}

std::vector<Section> book_sections(const std::vector<SourceFile>& files, std::string_view book) {
    const auto own = own_ids(files);
    std::string text;
    for (const auto& f : files) {
        if (!text.empty() && !text.ends_with('\n')) text += '\n';
        text += qualify_refs(f.text, book, own);
    }
    auto out = parse_sections(text);
    const auto prefix = std::string{book} + ":";
    for (std::size_t k = 0; k < out.size(); ++k) {
        if (out[k].id.empty()) out[k].id = qualified(book, std::to_string(k + 1));
        else if (!out[k].id.starts_with(prefix)) out[k].id = prefix + out[k].id;
        out[k].book = std::string{book};
    }
    return out;
}

core::Result<int> read_format(const toml::table& t, const std::filesystem::path& file) {
    const auto* node = t.get("format");
    if (!node) return kBookFormat;
    const auto value = node->value<std::int64_t>();
    if (!node->is_integer() || !value || *value < 1) return core::make_error(core::Errc::invalid_argument, say("book.error.bad_format", fmt::arg("file", shown(file))));
    if (*value > kBookFormat)
        return core::make_error(core::Errc::unsupported, say("book.error.format", fmt::arg("file", shown(file)), fmt::arg("format", *value),
                                                             fmt::arg("supported", kBookFormat)) +
                                                             " " + tr("book.error.update"));
    return static_cast<int>(*value);
}

struct MathAt {
    int line = 0;
    std::string text;
};

std::vector<MathAt> formulas(std::string_view text) {
    std::string plain;
    plain.reserve(text.size());
    bool fence = false;
    while (true) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end);
        if (fence_line(line)) fence = !fence;
        else if (!fence) plain += line;
        if (end == std::string_view::npos) break;
        plain += '\n';
        text.remove_prefix(end + 1);
    }
    std::vector<MathAt> out;
    const auto line_at = [&](std::size_t at) { return 1 + static_cast<int>(std::count(plain.begin(), plain.begin() + static_cast<std::ptrdiff_t>(at), '\n')); };
    for (std::size_t i = 0; i < plain.size();) {
        if (plain[i] == '`') {
            const auto close = plain.find('`', i + 1);
            i = close == std::string::npos ? plain.size() : close + 1;
            continue;
        }
        if (plain[i] == '\\' && i + 1 < plain.size()) {
            i += 2;
            continue;
        }
        if (plain[i] != '$') {
            ++i;
            continue;
        }
        const std::string_view delim = plain.compare(i, 2, "$$") == 0 ? "$$" : "$";
        std::size_t close = std::string::npos;
        for (std::size_t j = i + delim.size(); j < plain.size(); ++j) {
            if (plain[j] == '\\') {
                ++j;
                continue;
            }
            if (plain.compare(j, delim.size(), delim) == 0) {
                close = j;
                break;
            }
        }
        if (close == std::string::npos) break;
        out.push_back({line_at(i), plain.substr(i + delim.size(), close - i - delim.size())});
        i = close + delim.size();
    }
    return out;
}

bool section_exists(std::string_view id, std::string_view book, const std::set<std::string>& own) {
    if (const auto colon = id.find(':'); colon != std::string_view::npos) {
        if (id.substr(0, colon) == book) return own.contains(std::string{id.substr(colon + 1)});
        return find_section(id) != nullptr;
    }
    return own.contains(std::string{id}) || find_section(id) != nullptr;
}

void lint_files(const Book& book, const std::vector<SourceFile>& files, std::vector<BookIssue>& out) {
    const auto own = own_ids(files);
    std::map<std::string, std::pair<std::filesystem::path, int>> seen;
    for (const auto& f : files) {
        for_text_lines(f.text, [&](std::string_view line, int number) {
            const auto defined = heading_id(line);
            if (defined && !defined->empty()) {
                if (const auto [it, fresh] = seen.try_emplace(*defined, f.path, number); !fresh)
                    out.push_back({f.path, number, say("book.lint.duplicate", fmt::arg("id", *defined),
                                                       fmt::arg("where", shown(it->second.first.filename()) + ":" + std::to_string(it->second.second)))});
            }
            const auto definition_end = line.find_last_not_of(" \t") + 1;
            for (const auto& r : line_refs(line)) {
                if (r.brace) {
                    if (defined && r.at + r.length == definition_end) continue;
                    if (!section_exists(r.target, book.id, own)) out.push_back({f.path, number, say("book.lint.ref", fmt::arg("ref", "{#" + r.target + "}"))});
                } else if (r.target.starts_with("#")) {
                    if (!section_exists(std::string_view{r.target}.substr(1), book.id, own))
                        out.push_back({f.path, number, say("book.lint.ref", fmt::arg("ref", "(" + r.target + ")"))});
                } else if (r.target.starts_with("card:")) {
                    if (!find_card(std::string_view{r.target}.substr(5))) out.push_back({f.path, number, say("book.lint.card", fmt::arg("card", r.target))});
                }
            }
        });
        for (const auto& m : formulas(f.text))
            if (auto parsed = parse_latex(m.text); !parsed)
                out.push_back({f.path, m.line, say("book.lint.formula", fmt::arg("formula", m.text), fmt::arg("error", parsed.error().message))});
    }
}

}  // namespace

std::string Book::title() const {
    if (language() == Language::en && !title_en.empty()) return title_en;
    return title_ru.empty() ? (title_en.empty() ? id : title_en) : title_ru;
}

const std::vector<Section>& Book::sections() const {
    if (language() == Language::en) return sections_en.empty() ? sections_ru : sections_en;
    return sections_ru.empty() ? sections_en : sections_ru;
}

core::Result<Book> load_book(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return core::make_error(core::Errc::io_error, say("book.error.no_dir", fmt::arg("path", shown(dir))));
    const auto file = dir / "book.toml";
    const auto text = read_text(file);
    if (!text) return core::make_error(core::Errc::io_error, say("book.error.no_toml", fmt::arg("path", shown(dir))));
    toml::table t;
    try {
        t = toml::parse(*text, shown(file));
    } catch (const toml::parse_error& e) {
        return core::make_error(core::Errc::invalid_argument, say("book.error.toml", fmt::arg("file", shown(file)), fmt::arg("line", e.source().begin.line),
                                                                  fmt::arg("message", std::string{e.description()})));
    }
    auto format = read_format(t, file);
    if (!format) return std::unexpected{format.error()};
    Book book;
    book.dir = dir;
    book.format = *format;
    std::error_code full_ec;
    auto full = std::filesystem::absolute(dir, full_ec);
    if (full_ec) full = dir;
    full = full.lexically_normal();
    book.id = t["id"].value_or(shown(full.filename()));
    if (book.id.empty()) book.id = shown(full.parent_path().filename());
    if (!valid_id(book.id)) return core::make_error(core::Errc::invalid_argument, say("book.error.id", fmt::arg("file", shown(file)), fmt::arg("id", book.id)));
    book.title_ru = t["title"].value_or(std::string{});
    book.title_en = t["title_en"].value_or(std::string{});
    if (book.title_ru.empty() && book.title_en.empty()) book.title_ru = book.id;
    const auto ru = language_files(dir, "ru"), en = language_files(dir, "en");
    if (ru.empty() && en.empty()) return core::make_error(core::Errc::invalid_argument, say("book.error.no_text", fmt::arg("path", shown(dir))));
    if (!ru.empty()) book.sections_ru = book_sections(ru, book.id);
    if (!en.empty()) book.sections_en = book_sections(en, book.id);
    if (book.sections().empty()) return core::make_error(core::Errc::invalid_argument, say("book.error.no_text", fmt::arg("path", shown(dir))));
    return book;
}

std::vector<BookIssue> lint_book(const Book& book) {
    std::vector<BookIssue> out;
    for (const auto* lang : {"ru", "en"}) lint_files(book, language_files(book.dir, lang), out);
    return out;
}

void register_book(Book book) {
    auto& all = registry();
    const auto it = std::ranges::find(all, book.id, &Book::id);
    if (it != all.end()) *it = std::move(book);
    else all.push_back(std::move(book));
    ++version_counter();
}

void forget_book(std::string_view id) {
    if (std::erase_if(registry(), [&](const Book& b) { return b.id == id; }) > 0) ++version_counter();
}

std::span<const Book> books() { return registry(); }

const Book* find_book(std::string_view id) {
    for (const auto& b : registry())
        if (b.id == id) return &b;
    return nullptr;
}

std::size_t books_version() { return version_counter(); }

std::optional<std::filesystem::path> user_books_dir(const io::EnvLookup& env) {
    if (auto dir = io::config_dir(env)) return *dir / "books";
    return std::nullopt;
}

std::vector<std::filesystem::path> book_dirs(const std::filesystem::path& root) {
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    for (auto it = std::filesystem::directory_iterator{root, ec}; !ec && it != std::filesystem::directory_iterator{}; it.increment(ec))
        if (it->is_directory() && std::filesystem::exists(it->path() / "book.toml", ec)) out.push_back(it->path());
    std::ranges::sort(out);
    return out;
}

std::vector<std::string> register_book_dirs(std::span<const std::filesystem::path> dirs) {
    std::vector<std::string> errors;
    for (const auto& dir : dirs) {
        auto book = load_book(dir);
        if (!book) errors.push_back(book.error().message);
        else register_book(std::move(*book));
    }
    return errors;
}

BooksScope::BooksScope() : saved_{registry()} {}

BooksScope::~BooksScope() {
    registry() = std::move(saved_);
    ++version_counter();
}

std::vector<std::string> register_user_books(const io::EnvLookup& env) {
    const auto root = user_books_dir(env);
    if (!root) return {};
    return register_book_dirs(book_dirs(*root));
}

}  // namespace signals::theory
