#pragma once

#include "task.hpp"
#include <cstddef>
#include <functional>
#include <string>
#include <vector>
#include <vips/vips8>

using Logger = const std::function<void(const std::string &)> &;

#if defined(PDF_ENABLED)
vips::VImage load_pdf_page(const PageTask &task);
#endif
vips::VImage
load_archive_image(const PageTask &task, std::vector<std::byte> &image_buffer);

void process_input_page(vips::VImage img, const PageTask &task, Logger log);

std::vector<vips::VImage> prepare_spread_pages(
    vips::VImage img,
    const ProcessingSettings &settings,
    double spread_aspect_threshold = 1.2
);
vips::VImage prepare_output_image(
    vips::VImage img,
    const ProcessingSettings &settings,
    bool stretch_page_contrast
);
vips::VImage scale_image(
    vips::VImage img,
    double target_width,
    double target_height,
    VipsKernel resampler,
    bool linear_resample
);
vips::VImage remove_uniform_middle_columns(const vips::VImage &img);
vips::VImage
stretch_image_contrast(vips::VImage img, double max_contrast_stretch = 2.0);
