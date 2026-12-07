#pragma once

#include <span>
#include <string>
#include <vector>

#include "learn/task.hpp"

namespace signals::learn {

struct LintIssue {
    std::string task = {}, message = {};
    bool warning = false;
    std::string where = {};
};

std::vector<LintIssue> lint_task(const Task& t, std::span<const int> variants, const FileMap* files = nullptr);
std::vector<LintIssue> lint_course(const Course& c, std::span<const int> variants, const FileMap* files = nullptr);

}  // namespace signals::learn
