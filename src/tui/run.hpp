#pragma once

#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

#include "i18n/i18n.hpp"

namespace signals::tui {

struct Launch {
    std::vector<std::filesystem::path> books = {};
    std::optional<std::filesystem::path> course = {};
};

int run(std::optional<std::filesystem::path> file, std::string_view theme, std::optional<Language> language = std::nullopt, Launch launch = {});
void load_user_wavelets();

}  // namespace signals::tui
