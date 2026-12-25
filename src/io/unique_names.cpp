#include "include/unique_names.hpp"
#include <algorithm>
#include <cstdio>
#include <print>
#include <ranges>
#include <unordered_map>
#include <vector>

namespace unique_names {

static std::vector<PathComponents>
shortest_unique_suffixes(std::span<const fs::path> absolute_path_list) {
    if (absolute_path_list.empty()) {
        return {};
    }

    auto path_components_list = std::vector<PathComponents>{};
    auto extension_list = std::vector<std::string>{};

    for (const auto &path : absolute_path_list) {
        auto path_components
            = path.relative_path() | std::ranges::to<std::vector>();
        std::ranges::reverse(path_components);
        path_components_list.push_back(std::move(path_components));
    }

    const auto sorted_indices = [&] {
        const auto iota = std::views::iota(
            std::ptrdiff_t{0}, std::ssize(path_components_list)
        );
        auto indices = iota | std::ranges::to<std::vector>();
        std::ranges::sort(indices, {}, [&](ptrdiff_t index) {
            return path_components_list[index];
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

        const auto mismatch = std::ranges::mismatch(cur, next);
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
    std::vector<PathComponents> &path_components_list, char separator
) {
    auto path_list = std::vector<std::string>{};
    for (const auto &components : path_components_list) {
        auto path = components | std::views::transform([&](const fs::path &p) {
                        return p.string();
                    })
                  | std::views::join_with(separator)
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

std::vector<std::string>
for_output(std::span<const fs::path> absolute_path_list) {
    auto path_components_list = shortest_unique_suffixes(absolute_path_list);

    for (auto &components : path_components_list) {
        components.back().replace_extension();
    }

    auto paths = join_components(path_components_list, '_');

    auto path_count = std::unordered_map<std::string, int>{};
    for (const auto &path : paths) {
        path_count[path] += 1;
    }

    for (ptrdiff_t i = 0; i < std::ssize(paths); i += 1) {
        if (path_count[paths[i]] > 1) {
            const auto extension
                = absolute_path_list[i].extension().string().erase(0, 1);
            paths[i] += "_from_" + extension;
        }
    }

    return paths;
}

} // namespace unique_names