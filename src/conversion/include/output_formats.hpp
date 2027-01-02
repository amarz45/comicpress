#pragma once

#include "task.hpp"
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

enum class OutputFormat : std::uint8_t { EPUB, CBZ };

struct NoImagesError : std::runtime_error {
    NoImagesError() : std::runtime_error("no images") {
    }
};

void create_epub(
    const fs::path &image_dir,
    const fs::path &output_path,
    const std::string &title,
    ReadingDirection reading_direction
);

void create_cbz(const fs::path &image_dir, const fs::path &output_path);
