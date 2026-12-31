#pragma once

#include <filesystem>
#include <vector>

namespace reading_order {
namespace fs = std::filesystem;
void sort(std::vector<fs::path> &paths);
} // namespace reading_order