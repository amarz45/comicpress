#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace unique_names {

namespace fs = std::filesystem;

std::vector<std::string>
for_display(std::span<const fs::path> absolute_path_list);

std::vector<std::string> for_output(
    std::span<const fs::path> absolute_path_list,
    std::string_view extension_separator = "_from_"
);

} // namespace unique_names