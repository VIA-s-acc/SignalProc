#include "tui/screens/region_ui.hpp"

#include <algorithm>
#include <cmath>

#include <fmt/format.h>

#include "i18n/i18n.hpp"

namespace signals::tui {

std::string region_text(double t0, double t1) {
    const auto bound = [](double t) { return fmt::format("{:.10g}s", std::max(0.0, t)); };
    return bound(std::min(t0, t1)) + ".." + bound(std::max(t0, t1));
}

std::string region_prompt(const std::vector<std::string>& names, const std::string& text) {
    if (names.empty()) return fmt::format(fmt::runtime(tr("tui.region.prompt")), fmt::arg("region", text));
    std::string list;
    for (const auto& n : names) list += (list.empty() ? "" : ", ") + n;
    return fmt::format(fmt::runtime(tr("tui.region.prompt_names")), fmt::arg("region", text), fmt::arg("names", list));
}

}  // namespace signals::tui
