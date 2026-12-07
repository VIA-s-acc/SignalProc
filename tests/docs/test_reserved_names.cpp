#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <string>

namespace {

namespace fs = std::filesystem;

std::string code_only(std::string line) {
    static const std::regex strings{R"("(?:[^"\\]|\\.)*")"};
    line = std::regex_replace(line, strings, "\"\"");
    if (const auto at = line.find("//"); at != std::string::npos) line.erase(at);
    return line;
}

}  // namespace

TEST_CASE("no identifier in the code is named near or far", "[reserved-names]") {
    const fs::path root{SIGNALS_SOURCE_DIR};
    const std::regex word{R"(\b(near|far)\b)"};
    int files = 0;
    for (const auto* dir : {"src", "app", "tools", "bench"})
        for (const auto& e : fs::recursive_directory_iterator{root / dir}) {
            const auto ext = e.path().extension();
            if (ext != ".cpp" && ext != ".hpp") continue;
            ++files;
            std::ifstream in{e.path()};
            std::string line;
            for (int number = 1; std::getline(in, line); ++number)
                if (std::regex_search(code_only(line), word)) FAIL_CHECK(e.path().lexically_relative(root).generic_string() << ":" << number << ": " << line);
        }
    CHECK(files > 100);
}
