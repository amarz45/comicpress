#pragma once

#include <filesystem>
#include <vector>

namespace unique_names {

namespace fs = std::filesystem;

using PathComponents = std::vector<fs::path>;

std::vector<std::string>
for_display(std::span<const fs::path> absolute_path_list);

std::vector<std::string>
for_output(std::span<const fs::path> absolute_path_list);

} // namespace unique_names