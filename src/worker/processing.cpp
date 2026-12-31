#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#if defined(PDF_ENABLED)
#include <fpdfview.h>
#endif

#include "archive.hpp"
#include "include/processing.hpp"
#include "task.hpp"

using Logger = const std::function<void(const std::string &)> &;
using std::views::enumerate;

namespace fs = std::filesystem;

namespace {
struct SplitImage {
    vips::VImage left;
    vips::VImage right;
};
} // namespace

static void save_image(
    vips::VImage img, const PageTask &task, const std::string &base_path
);

#if defined(PDF_ENABLED)
static vips::VImage get_vips_img_from_pdf_page(
    FPDF_PAGE page,
    int input_index,
    int colour_mode,
    int bands,
    double ppi,
    int render_flags
);

static bool is_preview_greyscale(FPDF_PAGE page, int input_index);
#endif

static bool
is_greyscale(const vips::VImage &img, int threshold, int shrink_factor);
static bool is_two_page_spread(
    double image_width,
    double image_height,
    double display_width,
    double display_height,
    double threshold
);
static bool
is_uniform_column(const vips::VImage &img, int col, double threshold);
static bool should_image_stretch_contrast(
    const vips::VImage &img, const ProcessingSettings &settings
);

static vips::VImage
rotate_image(const vips::VImage &img, RotationDirection rotation_direction);
static SplitImage split_image(const vips::VImage &img);

#if defined(PDF_ENABLED)
const auto PDF_DEFAULT_RENDER_FLAGS = FPDF_ANNOT | FPDF_NO_NATIVETEXT;

vips::VImage load_pdf_page(const PageTask &task) {
    const FPDF_DOCUMENT doc
        = FPDF_LoadDocument(task.document.input_file.string().c_str(), nullptr);
    if (!doc) {
        throw std::runtime_error(
            "PDFium: Cannot open document. Error code: "
            + std::to_string(FPDF_GetLastError())
        );
    }

    const FPDF_PAGE page = FPDF_LoadPage(doc, task.page.input_index);
    if (!page) {
        FPDF_CloseDocument(doc);
        throw std::runtime_error(
            "PDFium: Failed to load page "
            + std::to_string(task.page.input_index)
        );
    }

    try {
        auto render_flags = PDF_DEFAULT_RENDER_FLAGS;

        auto render_page_greyscale = false;
        if (task.processing_settings.convert_pages_to_greyscale) {
            render_page_greyscale
                = is_preview_greyscale(page, task.page.input_index);
        }

        auto colour_mode = FPDFBitmap_BGR;
        auto bands = 3;
        if (render_page_greyscale) {
            colour_mode = FPDFBitmap_Gray;
            bands = 1;
            render_flags |= FPDF_GRAYSCALE;
        }
        else {
            render_flags |= FPDF_REVERSE_BYTE_ORDER;
        }

        auto img = get_vips_img_from_pdf_page(
            page,
            task.page.input_index,
            colour_mode,
            bands,
            task.processing_settings.pdf_pixel_density,
            render_flags
        );

        FPDF_ClosePage(page);
        FPDF_CloseDocument(doc);

        return img;
    }
    catch (...) {
        FPDF_ClosePage(page);
        FPDF_CloseDocument(doc);
        throw;
    }
}
#endif

vips::VImage
load_archive_image(const PageTask &task, std::vector<std::byte> &image_buffer) {
    if (!image_buffer.empty()) {
        std::abort();
    }

    auto archive = ArchiveReader::open(task.document.input_file);

    if (!archive) {
        throw std::runtime_error(
            "LibArchive: Could not open file: " + archive.error()
        );
    }

    while (true) {
        auto [entry, status] = archive->next();
        if (status == ArchiveReadStatus::Eof
            || status == ArchiveReadStatus::Fatal) {
            break;
        }
        if (status != ArchiveReadStatus::Ok
            && status != ArchiveReadStatus::Warn) {
            continue;
        }
        const auto *const path_name = entry.pathname();
        if (path_name == nullptr) {
            continue;
        }

        if (path_name == task.page.input_image_path_in_archive) {
            if (!entry.size_is_set()) {
                throw std::runtime_error(
                    "LibArchive: Unknown entry size for '"
                    + task.page.input_image_path_in_archive + "'"
                );
            }
            const auto size = entry.size();
            if (size <= 0) {
                throw std::runtime_error(
                    "LibArchive: Invalid entry size for '"
                    + task.page.input_image_path_in_archive + "'"
                );
            }
            image_buffer.resize(static_cast<size_t>(size));
            auto bytes_read
                = archive->read_data(image_buffer.data(), image_buffer.size());
            if (!bytes_read) {
                throw std::runtime_error(
                    "LibArchive: Read error for '"
                    + task.page.input_image_path_in_archive
                    + "': " + bytes_read.error()
                );
            }
            image_buffer.resize(*bytes_read);
            break;
        }
    }

    if (image_buffer.empty()) {
        throw std::runtime_error(
            "Could not find or read '" + task.page.input_image_path_in_archive
            + "'"
        );
    }

    vips::VImage img = vips::VImage::new_from_buffer(
        image_buffer.data(), image_buffer.size(), ""
    );
    return img;
}

std::vector<vips::VImage> prepare_spread_pages(
    vips::VImage img,
    const ProcessingSettings &settings,
    double spread_aspect_threshold
) {
    const auto two_page_spread = is_two_page_spread(
        img.width(),
        img.height(),
        settings.page_width,
        settings.page_height,
        spread_aspect_threshold
    );

    if (two_page_spread && settings.remove_spine) {
        img = remove_uniform_middle_columns(img);
    }

    using enum DoublePageSpreadActions;
    const auto action = settings.double_page_spread_action;
    const auto rotate_option = action == ROTATE || action == BOTH;
    const auto split_option = action == SPLIT || action == BOTH;

    auto output_images = std::vector<vips::VImage>{};
    if (!two_page_spread) {
        output_images.push_back(img);
    }
    else if (!split_option) {
        if (rotate_option) {
            img = rotate_image(img, settings.rotation_direction);
        }
        output_images.push_back(img);
    }
    else if (split_option) {
        auto [left, right] = split_image(img);
        if (rotate_option) {
            img = rotate_image(img, settings.rotation_direction);
            output_images.push_back(img);
        }
        if (settings.reading_direction == ReadingDirection::LTR) {
            output_images.push_back(left);
            output_images.push_back(right);
        }
        else {
            output_images.push_back(right);
            output_images.push_back(left);
        }
    }

    return output_images;
}

void process_input_page(vips::VImage img, const PageTask &task, Logger log) {
    try {
        const auto base_path = task.document.output_temp_image_dir
                             / task.page.output_image_path_prefix;
        auto base_path_str = base_path.string();
        fs::create_directories(base_path.parent_path());

        const auto apply_contrast_stretch
            = should_image_stretch_contrast(img, task.processing_settings);

        if (task.processing_settings.convert_pages_to_greyscale) {
            img = img.colourspace(VIPS_INTERPRETATION_B_W);
        }

        const auto output_images
            = prepare_spread_pages(img, task.processing_settings);

        const auto save
            = [&](const vips::VImage &image, const std::string &path) {
                  const auto prepared_image = prepare_output_image(
                      image, task.processing_settings, apply_contrast_stretch
                  );
                  save_image(prepared_image, task, path);
              };

        if (output_images.size() == 1) {
            save(output_images[0], base_path_str);
        }
        else {
            for (const auto &[i, image] : enumerate(output_images)) {
                save(image, std::format("{}_{}", base_path_str, i));
            }
        }
    }
    catch (const vips::VError &e) {
        log("  -> VIPS Error processing in-memory image "
            + task.page.output_image_path_prefix + ": " + e.what());
    }
}

vips::VImage prepare_output_image(
    vips::VImage img,
    const ProcessingSettings &settings,
    bool stretch_page_contrast
) {
    struct BlobDeleter {
        void operator()(VipsBlob *blob) const noexcept {
            vips_area_unref(VIPS_AREA(blob));
        }
    };
    using Blob = std::unique_ptr<VipsBlob, BlobDeleter>;

    if (settings.scale_pages) {
        img = scale_image(
            img,
            settings.page_width,
            settings.page_height,
            settings.page_resampler,
            settings.linear_light_resampling
        );
    }

    const auto bit_depth = static_cast<int>(settings.bit_depth);

    // Build fresh palette options per save: a VOption is consumed by
    // the operation it is passed to, so it must not be reused across
    // calls.
    const auto make_palette_options = [&] {
        return vips::VImage::option()
            ->set("palette", true)
            ->set("bitdepth", bit_depth)
            ->set("dither", settings.dither)
            ->set("effort", 10);
    };

    // Quantize FIRST so the palette is built from the original tones.
    // Doing this before the contrast stretch matters: it ensures that
    // each page stretches the full colour range.
    if (settings.quantize_pages) {
        const auto png_blob = Blob{
            img.pngsave_buffer(make_palette_options()->set("compression", 0))
        };
        img = img.pngload_buffer(png_blob.get());
    }

    if (stretch_page_contrast) {
        img = stretch_image_contrast(img);
    }

    return img;
}

void save_image(
    vips::VImage img, const PageTask &task, const std::string &base_path
) {
    if (task.processing_settings.image_format == ImageFormat::PNG) {
        const auto output_path = base_path + ".png";
        // The image was already quantized above. The cheapest settings only
        // rebuild the palette without requantizing: libimagequant reuses the
        // colours exactly.
        auto options = vips::VImage::option();
        const auto bit_depth
            = static_cast<int>(task.processing_settings.bit_depth);
        if (task.processing_settings.quantize_pages) {
            options = options->set("palette", true)
                          ->set("bitdepth", bit_depth)
                          ->set("dither", 0.0)
                          ->set("effort", 1);
        }
        img.pngsave(
            output_path.c_str(),
            options->set(
                "compression", task.processing_settings.compression_effort
            )
        );
        return;
    }

    auto options = vips::VImage::option();
    switch (task.processing_settings.image_format) {
    case ImageFormat::AVIF: {
        const auto output_path = base_path + ".avif";
        options
            = options->set("compression", VIPS_FOREIGN_HEIF_COMPRESSION_AV1)
                  ->set("effort", task.processing_settings.compression_effort)
                  ->set("subsample_mode", VIPS_FOREIGN_SUBSAMPLE_ON);
        if (task.processing_settings.compression_type
            == CompressionType::LOSSY) {
            options = options->set("Q", task.processing_settings.quality);
        }
        else {
            options = options->set("lossless", true);
        }
        img.heifsave(output_path.c_str(), options);
        break;
    }
    case ImageFormat::JPEG: {
        const auto output_path = base_path + ".jpg";
        img.jpegsave(
            output_path.c_str(),
            options->set("Q", task.processing_settings.quality)
        );
        break;
    }
    case ImageFormat::JPEG_XL: {
        const auto output_path = base_path + ".jxl";
        options = options->set(
            "effort", task.processing_settings.compression_effort
        );
        if (task.processing_settings.compression_type
            == CompressionType::LOSSLESS) {
            options = options->set("distance", 0.0);
        }
        else if (
            task.processing_settings.quality_type == QualityType::DISTANCE
        ) {
            options
                = options->set("distance", task.processing_settings.quality);
        }
        else {
            options = options->set("Q", task.processing_settings.quality);
        }
        img.jxlsave(output_path.c_str(), options);
        break;
    }
    case ImageFormat::WEBP: {
        const auto output_path = base_path + ".webp";
        options = options->set(
            "effort", task.processing_settings.compression_effort
        );
        if (task.processing_settings.compression_type
            == CompressionType::LOSSY) {
            options = options->set("Q", task.processing_settings.quality);
        }
        else {
            options = options->set("lossless", true);
        }
        img.webpsave(output_path.c_str(), options);
        break;
    }
    case ImageFormat::PNG:
        // Handled above, before the shared option object is built.
        break;
    }
}

#if defined(PDF_ENABLED)
vips::VImage get_vips_img_from_pdf_page(
    FPDF_PAGE page,
    int input_index,
    int colour_mode,
    int bands,
    double ppi,
    int render_flags
) {
    const auto width_pt = FPDF_GetPageWidth(page);
    const auto height_pt = FPDF_GetPageHeight(page);
    const auto scale = ppi / 72.0;
    const auto width = static_cast<int>(std::lround(width_pt * scale));
    const auto height = static_cast<int>(std::lround(height_pt * scale));
    const int stride = width * bands;

    const auto buf_size = static_cast<size_t>(width)
                        * static_cast<size_t>(height)
                        * static_cast<size_t>(bands);
    const auto buf = malloc(buf_size);
    if (!buf) {
        throw std::runtime_error(
            "PDFium: Failed to allocate bitmap buffer for page "
            + std::to_string(input_index)
        );
    }

    const FPDF_BITMAP bitmap
        = FPDFBitmap_CreateEx(width, height, colour_mode, buf, stride);
    if (!bitmap) {
        free(buf);
        throw std::runtime_error(
            "PDFium: Failed to create bitmap for page "
            + std::to_string(input_index)
        );
    }

    // Fill with white background and render.
    FPDFBitmap_FillRect(bitmap, 0, 0, width, height, 0xFFFFFFFF);
    FPDF_RenderPageBitmap(bitmap, page, 0, 0, width, height, 0, render_flags);
    FPDFBitmap_Destroy(bitmap);

    auto img = vips::VImage::new_from_memory_steal(
        buf, buf_size, width, height, bands, VIPS_FORMAT_UCHAR
    );

    return img;
}
#endif

vips::VImage remove_uniform_middle_columns(const vips::VImage &img) {
    const double max_fraction = 0.1;
    int width = img.width();
    const int height = img.height();
    int mid = width / 2;

    const double global_range = img.max() - img.min();
    if (global_range == 0) {
        return img.copy();
    }

    // Helper lambda to find the bounds of the uniform middle section
    const auto get_uniform_bounds = [&](double threshold) {
        int left = mid;
        while (left >= 0 && is_uniform_column(img, left, threshold)) {
            left -= 1;
        }

        int right = mid + 1;
        while (right < width && is_uniform_column(img, right, threshold)) {
            right += 1;
        }
        return std::make_pair(left, right);
    };

    int best_left_bound = mid;
    int best_right_bound = mid + 1;

    // First, attempt with the highest possible threshold.
    const auto bounds_at_max = get_uniform_bounds(global_range);
    const int remove_width_at_max
        = bounds_at_max.second - bounds_at_max.first - 1;
    const double frac_at_max = static_cast<double>(remove_width_at_max) / width;

    if (frac_at_max <= max_fraction) {
        // The max threshold is acceptable, so we use its results directly.
        best_left_bound = bounds_at_max.first;
        best_right_bound = bounds_at_max.second;
    }
    else {
        // Max threshold was too aggressive. Fall back to binary search to
        // find a smaller, acceptable threshold.
        double low = 0.0;
        double high = global_range;
        const int max_iter = 20;

        for (int iter = 0; iter < max_iter; iter += 1) {
            const double mid_th = (low + high) / 2.0;
            const auto bounds = get_uniform_bounds(mid_th);
            const int remove_width = bounds.second - bounds.first - 1;
            const double frac = static_cast<double>(remove_width) / width;

            if (frac > max_fraction) {
                high = mid_th;
            }
            else {
                low = mid_th;
                best_left_bound = bounds.first;
                best_right_bound = bounds.second;
            }
        }
    }

    const int remove_width = best_right_bound - best_left_bound - 1;

    if (remove_width <= 0) {
        return img.copy();
    }

    const int left_width = best_left_bound + 1;
    const int right_width = width - best_right_bound;

    if (left_width <= 0) {
        return img.extract_area(best_right_bound, 0, right_width, height);
    }
    else if (right_width <= 0) {
        return img.extract_area(0, 0, left_width, height);
    }
    else {
        const vips::VImage left_part
            = img.extract_area(0, 0, left_width, height);
        const vips::VImage right_part
            = img.extract_area(best_right_bound, 0, right_width, height);
        return left_part.join(right_part, VIPS_DIRECTION_HORIZONTAL);
    }
}

#if defined(PDF_ENABLED)
bool is_preview_greyscale(FPDF_PAGE page, int input_index) {
    const auto render_flags
        = PDF_DEFAULT_RENDER_FLAGS | FPDF_RENDER_NO_SMOOTHTEXT
        | FPDF_RENDER_NO_SMOOTHIMAGE | FPDF_RENDER_NO_SMOOTHPATH;
    const auto preview_img = get_vips_img_from_pdf_page(
        page, input_index, FPDFBitmap_BGR, 3, 10.0, render_flags
    );
    return is_greyscale(preview_img, 20, 1);
}
#endif

bool is_greyscale(const vips::VImage &img, int threshold, int shrink_factor) {
    if (img.bands() < 3) {
        return true;
    }

    const auto pixels = [&] {
        auto pixels = img;
        if (shrink_factor > 1) {
            pixels = pixels.shrink(shrink_factor, shrink_factor);
        }
        if (pixels.interpretation() != VIPS_INTERPRETATION_sRGB) {
            pixels = pixels.colourspace(VIPS_INTERPRETATION_sRGB);
        }
        return pixels.copy_memory();
    }();

    const auto *data = static_cast<const unsigned char *>(pixels.data());
    if (data == nullptr) {
        throw vips::VError();
    }

    const auto num_pixels
        = static_cast<std::size_t>(pixels.width()) * pixels.height();
    const auto num_bands = static_cast<std::size_t>(pixels.bands());

    for (auto i = 0uz; i < num_pixels; i += 1) {
        const auto *rgb = data + i * num_bands;
        const auto [min, max] = std::minmax({rgb[0], rgb[1], rgb[2]});
        if (max - min > threshold) {
            return false;
        }
    }

    return true;
}

bool is_two_page_spread(
    double image_width,
    double image_height,
    double display_width,
    double display_height,
    double threshold
) {
    if (display_width > display_height) {
        return false;
    }

    const auto image_aspect = image_width / image_height;
    return image_aspect > threshold;
}

bool should_image_stretch_contrast(
    const vips::VImage &img, const ProcessingSettings &settings
) {
    return settings.stretch_page_contrast && is_greyscale(img, 20, 8);
}

bool is_uniform_column(const vips::VImage &img, int col, double threshold) {
    const vips::VImage column = img.extract_area(col, 0, 1, img.height());
    return column.max() - column.min() < threshold;
}

vips::VImage
rotate_image(const vips::VImage &img, RotationDirection rotation_direction) {
    switch (rotation_direction) {
    case RotationDirection::CLOCKWISE:
        return img.rot90();
    case RotationDirection::COUNTERCLOCKWISE:
        return img.rot270();
    }
    std::abort();
}

SplitImage split_image(const vips::VImage &img) {
    const auto width = img.width();
    const auto height = img.height();
    const auto middle = width / 2;

    const auto left = img.extract_area(0, 0, middle, height);
    const auto right = img.extract_area(middle, 0, width - middle, height);

    return {.left = left, .right = right};
}

vips::VImage scale_image(
    vips::VImage img,
    double target_width,
    double target_height,
    VipsKernel resampler,
    bool linear_resample
) {
    const auto gap = 0.0;
    const auto width_ratio = target_width / img.width();
    const auto height_ratio = target_height / img.height();
    const double scale = std::min(width_ratio, height_ratio);

    if (!linear_resample) {
        return img.resize(
            scale,
            vips::VImage::option()->set("kernel", resampler)->set("gap", gap)
        );
    }

    VipsInterpretation interpretation_linear;
    VipsInterpretation interpretation_gamma;
    std::string colourspace_gamma;
    if (img.bands() < 3) {
        interpretation_linear = VIPS_INTERPRETATION_GREY16;
        interpretation_gamma = VIPS_INTERPRETATION_B_W;
        colourspace_gamma = "sgrey";
    }
    else {
        interpretation_linear = VIPS_INTERPRETATION_scRGB;
        interpretation_gamma = VIPS_INTERPRETATION_sRGB;
        colourspace_gamma = "srgb";
    }

    const auto has_icc = img.get_typeof(VIPS_META_ICC_NAME) != 0;
    if (has_icc) {
        img = img.icc_import(vips::VImage::option()->set("pcs", VIPS_PCS_XYZ));
    }
    else {
        img = img.colourspace(interpretation_linear);
    }

    if (img.has_alpha()) {
        img = img.premultiply();
    }

    img = img.resize(
        scale, vips::VImage::option()->set("kernel", resampler)->set("gap", gap)
    );

    if (img.has_alpha()) {
        img = img.unpremultiply();
    }

    if (has_icc) {
        img = img.icc_export(
            vips::VImage::option()
                ->set("pcs", VIPS_PCS_XYZ)
                ->set("output_profile", colourspace_gamma.c_str())
        );
    }
    else {
        img = img.colourspace(interpretation_gamma);
    }

    return img;
}

vips::VImage
stretch_image_contrast(vips::VImage img, double max_contrast_stretch) {
    const auto min = img.min();
    const auto max = img.max();

    const auto range = max - min;
    if (range * max_contrast_stretch < 255.0) {
        return img;
    }

    const auto scale = 255.0 / (max - min);
    const auto offset = -min * scale + 0.5;
    img = img.linear(scale, offset);
    img = img.cast(VIPS_FORMAT_UCHAR);
    return img;
}
