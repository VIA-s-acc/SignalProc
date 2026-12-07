#pragma once

#include <map>
#include <set>

#include <cstddef>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "core/error.hpp"

namespace signals::tui {

enum class RecentKind { audio, graph };

struct SessionMark {
    double at = 0;
    std::string text;
};

struct Session {
    std::string theme;
    int tab = 0;
    std::vector<std::filesystem::path> audio, graphs;
    std::map<std::string, std::vector<SessionMark>> marks = {};
    std::vector<std::filesystem::path> books = {};
    std::filesystem::path course = {};
};

inline constexpr std::size_t kRecentFiles = 10;

std::filesystem::path session_path(const std::filesystem::path& prefs_file);
Session load_session(const std::filesystem::path& file);
core::Result<void> save_session(const std::filesystem::path& file, const Session& session);
void remember(std::vector<std::filesystem::path>& list, const std::filesystem::path& file);

class SessionStore {
public:
    explicit SessionStore(std::filesystem::path file);
    Session get() const;
    std::vector<std::filesystem::path> recent(RecentKind kind) const;
    void remember(RecentKind kind, const std::filesystem::path& file);
    void forget_recent();
    void set_theme(std::string name);
    void set_tab(int tab);
    std::vector<SessionMark> marks(const std::filesystem::path& file) const;
    void set_marks(const std::filesystem::path& file, std::vector<SessionMark> marks);
    std::vector<std::filesystem::path> books() const;
    void remember_book(const std::filesystem::path& dir);
    void forget_book(const std::filesystem::path& dir);
    std::filesystem::path course() const;
    void set_course(const std::filesystem::path& dir);
    bool fresh() const { return fresh_; }
    void save_now() const;

private:
    void save() const;
    std::filesystem::path file_;
    mutable std::mutex mutex_;
    mutable Session session_;
    std::set<std::string> touched_marks_;
    bool fresh_ = true;
};

}  // namespace signals::tui
