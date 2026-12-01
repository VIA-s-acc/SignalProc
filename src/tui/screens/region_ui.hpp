#pragma once

#include <string>
#include <vector>

namespace signals::tui {

std::string region_text(double t0, double t1);
std::string region_prompt(const std::vector<std::string>& names, const std::string& text);

}  // namespace signals::tui
