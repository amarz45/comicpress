#include "include/reading_order.hpp"
#include <QCollator>
#include <QLocale>
#include <QString>
#include <Qt>
#include <algorithm>
#include <compare>
#include <filesystem>
#include <ranges>
#include <tuple>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

// Constructing a QCollator builds locale tables, so keep one around rather than
// paying for it on every comparison. Pinned to the en_US locale so page order
// doesn’t shift with the user’s system locale.
static QCollator &filename_collator() {
    static auto collator = [] {
        auto collator
            = QCollator(QLocale(QLocale::English, QLocale::UnitedStates));
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        return collator;
    }();
    return collator;
}

namespace {
struct SplitPath {
    fs::path path_no_extension;
    fs::path extension;
};
} // namespace

static bool path_comparator(const SplitPath &a, const SplitPath &b) {
    const auto path_component_comparator
        = [](const auto &a, const auto &b) -> std::weak_ordering {
        const auto a_qstr = QString::fromStdString(a.string());
        const auto b_qstr = QString::fromStdString(b.string());
        return filename_collator().compare(a_qstr, b_qstr) <=> 0;
    };

    const auto path_no_extension_cmp = std::lexicographical_compare_three_way(
        a.path_no_extension.begin(),
        a.path_no_extension.end(),
        b.path_no_extension.begin(),
        b.path_no_extension.end(),
        path_component_comparator
    );
    if (std::is_neq(path_no_extension_cmp)) {
        return std::is_lt(path_no_extension_cmp);
    }

    const auto extension_cmp
        = path_component_comparator(a.extension, b.extension);
    if (std::is_neq(extension_cmp)) {
        return std::is_lt(extension_cmp);
    }

    // If case-insensitive comparison ties (e.g., `page1.png` and
    // `Page1.png` tie), fall back to standard string comparison as a
    // tie-breaker.
    return std::tie(a.path_no_extension, a.extension)
         < std::tie(b.path_no_extension, b.extension);
}

namespace reading_order {
void sort(std::vector<fs::path> &paths) {
    const auto split_path = [](fs::path &&path) {
        auto extension = path.extension();
        auto &path_no_extension = path;
        path_no_extension.replace_extension();
        return SplitPath{
            .path_no_extension = std::move(path_no_extension),
            .extension = std::move(extension),
        };
    };
    const auto join_path = [](SplitPath &&path) {
        auto &path_joined = path.path_no_extension;
        path_joined += path.extension;
        return std::move(path_joined);
    };

    auto paths_split = paths | std::views::as_rvalue
                     | std::views::transform(split_path)
                     | std::ranges::to<std::vector>();
    std::ranges::sort(paths_split, path_comparator);
    std::ranges::transform(
        paths_split | std::views::as_rvalue, paths.begin(), join_path
    );
}
} // namespace reading_order