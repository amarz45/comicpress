#include "include/unique_names.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unicode/bytestream.h>
#include <unicode/casemap.h>
#include <unicode/stringpiece.h>
#include <unicode/utypes.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace unique_names {

using PathComponents = std::vector<std::string>;

static std::string to_utf8(const fs::path &path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}

static std::string to_lower(const std::string &path) {
    auto result = std::string{};
    const auto source = icu::StringPiece(path);
    auto sink = icu::StringByteSink(&result);
    auto error = UErrorCode{};
    icu::CaseMap::utf8Fold(0, source, sink, nullptr, error);
    if (U_FAILURE(error)) {
        std::abort();
    }
    return result;
}

static void deduplicate(std::vector<std::string> &paths_no_extension) {
    auto unique = std::unordered_set<std::string>{};
    const auto key = to_lower;
    for (auto &path : paths_no_extension) {
        auto candidate = path;
        auto count = 2;
        while (unique.contains(key(candidate))) {
            candidate = path + "_" + std::to_string(count);
            count += 1;
        }
        path = candidate;
        unique.insert(key(candidate));
    }
}

static std::vector<PathComponents>
shortest_unique_suffixes(std::span<const fs::path> absolute_path_list) {
    if (absolute_path_list.empty()) {
        return {};
    }

    auto path_components_list = std::vector<PathComponents>{};
    path_components_list.reserve(absolute_path_list.size());
    for (const auto &path : absolute_path_list) {
        auto path_components = path.relative_path()
                             | std::views::transform(to_utf8)
                             | std::ranges::to<std::vector>();
        std::ranges::reverse(path_components);
        path_components_list.push_back(std::move(path_components));
    }

    const auto sorted_indices = [&] {
        const auto iota = std::views::iota(
            std::ptrdiff_t{0}, std::ssize(path_components_list)
        );
        auto indices = iota | std::ranges::to<std::vector>();
        std::ranges::sort(indices, {}, [&](ptrdiff_t index) {
            const auto &components = path_components_list[index];
            return components | std::views::transform(to_lower)
                 | std::ranges::to<std::vector>();
        });
        return indices;
    }();

    const auto shrink_size
        = [&](PathComponents &components, ptrdiff_t target_size) {
              const auto size = std::min(std::ssize(components), target_size);
              components.resize(size);
          };

    ptrdiff_t prev_component_count = 1;
    for (ptrdiff_t i = 0; i + 1 < std::ssize(path_components_list); i += 1) {
        auto &cur = path_components_list[sorted_indices[i]];
        auto &next = path_components_list[sorted_indices[i + 1]];

        const auto mismatch
            = std::ranges::mismatch(cur, next, {}, to_lower, to_lower);
        const auto new_component_count = mismatch.in1 - cur.begin() + 1;

        const auto cur_size
            = std::max(prev_component_count, new_component_count);
        shrink_size(cur, cur_size);
        std::ranges::reverse(cur);

        prev_component_count = new_component_count;
    }
    auto &back = path_components_list[sorted_indices.back()];
    shrink_size(back, prev_component_count);
    std::ranges::reverse(back);

    return path_components_list;
}

static std::vector<std::string> join_components(
    const std::vector<PathComponents> &path_components_list, char separator
) {
    auto path_list = std::vector<std::string>{};
    for (const auto &components : path_components_list) {
        auto path = components | std::views::join_with(separator)
                  | std::ranges::to<std::string>();
        path_list.push_back(std::move(path));
    }
    return path_list;
}

std::vector<std::string>
for_display(std::span<const fs::path> absolute_path_list) {
    auto path_components_list = shortest_unique_suffixes(absolute_path_list);
    return join_components(path_components_list, '/');
}

std::vector<std::string> for_output(
    std::span<const fs::path> absolute_path_list,
    std::string_view extension_separator
) {
    auto path_components_list = shortest_unique_suffixes(absolute_path_list);

    for (auto &components : path_components_list) {
        auto &filename = components.back();
        const auto dot = filename.rfind('.');
        if (dot != std::string::npos && dot != 0) {
            filename.erase(dot);
        }
    }

    auto paths = join_components(path_components_list, '_');

    auto path_count = std::unordered_map<std::string, int>{};
    const auto key = to_lower;
    for (const auto &path : paths) {
        path_count[key(path)] += 1;
    }

    for (auto [path, input_path] : std::views::zip(paths, absolute_path_list)) {
        if (path_count[key(path)] > 1) {
            auto input_extension = to_utf8(input_path.extension());
            input_extension.erase(0, 1); // remove the dot
            path += extension_separator;
            path += input_extension;
        }
    }

    deduplicate(paths);
    return paths;
}

} // namespace unique_names