#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <numeric>
#include <random>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <vector>
#include <vips/vips8>

#include "processing.hpp"

namespace {
class VipsEnvironment : public ::testing::Environment {
  public:
    void SetUp() override {
        ASSERT_EQ(VIPS_INIT("processing_test"), 0);
        // Stop the operation cache from holding loaded files open, so that
        // temporary output directories can be deleted on Windows.
        vips_cache_set_max_files(0);
    }

    void TearDown() override {
        vips_shutdown();
    }
};

[[maybe_unused]] auto *const vips_env
    = ::testing::AddGlobalTestEnvironment(new VipsEnvironment);

vips::VImage vimage_from_greyscale_pixels(
    const std::vector<unsigned char> &pixels, int width, int height
) {
    return vips::VImage::new_from_memory_copy(
        pixels.data(), pixels.size(), width, height, 1, VIPS_FORMAT_UCHAR
    );
}

std::vector<unsigned char> read_pixels(const vips::VImage &img) {
    const auto mem = img.copy_memory();
    const auto size
        = static_cast<size_t>(mem.width()) * mem.height() * mem.bands();
    const auto *data = static_cast<const unsigned char *>(mem.data());
    auto out = std::vector<unsigned char>(size);
    std::ranges::copy(std::span(data, size), out.begin());
    return out;
}

std::size_t count_distinct_pixels(const vips::VImage &img) {
    const auto pixels = read_pixels(img);
    auto distinct = std::set<std::vector<unsigned char>>{};
    for (const auto pixel : pixels | std::views::chunk(img.bands())) {
        distinct.emplace(pixel.begin(), pixel.end());
    }
    return distinct.size();
}

// A 16x16 image containing every grey level from 0 to 255 exactly once.
vips::VImage full_range_gradient() {
    auto pixels = std::vector<unsigned char>(256);
    std::ranges::iota(pixels, static_cast<unsigned char>(0));
    return vimage_from_greyscale_pixels(pixels, 16, 16);
}

// A solid sRGB image of the given colour.
vips::VImage solid_srgb(int width, int height, const std::vector<double> &rgb) {
    return vips::VImage::black(width, height)
        .new_from_image(rgb)
        .copy(
            vips::VImage::option()->set(
                "interpretation", VIPS_INTERPRETATION_sRGB
            )
        );
}

vips::VImage
scale_to_fit(const vips::VImage &img, int target_width, int target_height) {
    return scale_image(
        img, target_width, target_height, VIPS_KERNEL_NEAREST, false
    );
}
} // namespace

TEST(StretchImageContrast, FullRangeRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        0,
        64,
        128,
        255,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), input);
}

TEST(StretchImageContrast, AllBlackRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        0,
        0,
        0,
        0,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), input);
}

TEST(StretchImageContrast, AllWhiteRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        255,
        255,
        255,
        255,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), input);
}

TEST(StretchImageContrast, StretchesWithinMaxFactor) {
    // Range = 150, factor = 255 / 150 = 1.7 <= 2.0.
    const auto input = std::vector<unsigned char>{
        50,
        100,
        150,
        200,
    };
    const auto expected = std::vector<unsigned char>{
        0,
        85,
        170,
        255,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), expected);
}

TEST(StretchImageContrast, DoesNotStretchBeyondMaxFactor) {
    // Range = 127, factor = 255 / 127 > 2.0.
    const auto input = std::vector<unsigned char>{
        50,
        100,
        150,
        177,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), input);
}

TEST(PrepareSpreadPages, ActionNoneNonSpreadRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        1,
        2,
        3,
        4,
        5,
        6,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 3);

    auto settings = ProcessingSettings{};
    settings.page_width = 100;
    settings.page_height = 200;
    settings.double_page_spread_action = DoublePageSpreadActions::NONE;
    settings.remove_spine = false;

    const auto result = prepare_spread_pages(img, settings, 1.2);

    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0].width(), 2);
    EXPECT_EQ(result[0].height(), 3);
    EXPECT_EQ(read_pixels(result[0]), input);
}

TEST(PrepareSpreadPages, ActionNoneSpreadRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        1,
        2,
        3,
        4,
        5,
        6,
    };
    const auto img = vimage_from_greyscale_pixels(input, 3, 2);

    auto settings = ProcessingSettings{};
    settings.page_width = 100;
    settings.page_height = 200;
    settings.double_page_spread_action = DoublePageSpreadActions::NONE;
    settings.remove_spine = false;

    const auto result = prepare_spread_pages(img, settings, 1.2);

    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0].width(), 3);
    EXPECT_EQ(result[0].height(), 2);
    EXPECT_EQ(read_pixels(result[0]), input);
}

TEST(PrepareSpreadPages, ActionBothBelowThresholdRemainsUnchanged) {
    // Aspect ratio = 2 / 3 < 1.2.
    const auto input = std::vector<unsigned char>{
        1,
        2,
        3,
        4,
        5,
        6,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 3);

    auto settings = ProcessingSettings{};
    settings.page_width = 100;
    settings.page_height = 200;
    settings.double_page_spread_action = DoublePageSpreadActions::BOTH;
    settings.remove_spine = false;

    const auto result = prepare_spread_pages(img, settings, 1.2);

    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0].width(), 2);
    EXPECT_EQ(result[0].height(), 3);
    EXPECT_EQ(read_pixels(result[0]), input);
}

TEST(PrepareSpreadPages, LandscapeDisplayRemainsUnchanged) {
    // Aspect ratio = 3 / 2 > 1.2, but target display is landscape.
    const auto input = std::vector<unsigned char>{
        1,
        2,
        3,
        4,
        5,
        6,
    };
    const auto img = vimage_from_greyscale_pixels(input, 3, 2);

    auto settings = ProcessingSettings{};
    settings.page_width = 200;
    settings.page_height = 100;
    settings.double_page_spread_action = DoublePageSpreadActions::ROTATE;
    settings.remove_spine = false;

    const auto result = prepare_spread_pages(img, settings, 1.2);

    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0].width(), 3);
    EXPECT_EQ(result[0].height(), 2);
    EXPECT_EQ(read_pixels(result[0]), input);
}

TEST(PrepareSpreadPages, RotatesClockwiseWhenSpread) {
    // Aspect ratio = 3 / 2 > 1.2.
    const auto input = std::vector<unsigned char>{
        1,
        2,
        3,
        4,
        5,
        6,
    };
    const auto expected = std::vector<unsigned char>{
        4,
        1,
        5,
        2,
        6,
        3,
    };
    const auto img = vimage_from_greyscale_pixels(input, 3, 2);

    auto settings = ProcessingSettings{};
    settings.page_width = 100;
    settings.page_height = 200;
    settings.double_page_spread_action = DoublePageSpreadActions::ROTATE;
    settings.rotation_direction = RotationDirection::CLOCKWISE;
    settings.remove_spine = false;

    const auto result = prepare_spread_pages(img, settings, 1.2);

    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0].width(), 2);
    EXPECT_EQ(result[0].height(), 3);
    EXPECT_EQ(read_pixels(result[0]), expected);
}

TEST(PrepareSpreadPages, RotatesCounterclockwiseWhenSpread) {
    // Aspect ratio = 3 / 2 > 1.2.
    const auto input = std::vector<unsigned char>{
        1,
        2,
        3,
        4,
        5,
        6,
    };
    const auto expected = std::vector<unsigned char>{
        3,
        6,
        2,
        5,
        1,
        4,
    };
    const auto img = vimage_from_greyscale_pixels(input, 3, 2);

    auto settings = ProcessingSettings{};
    settings.page_width = 100;
    settings.page_height = 200;
    settings.double_page_spread_action = DoublePageSpreadActions::ROTATE;
    settings.rotation_direction = RotationDirection::COUNTERCLOCKWISE;
    settings.remove_spine = false;

    const auto result = prepare_spread_pages(img, settings, 1.2);

    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0].width(), 2);
    EXPECT_EQ(result[0].height(), 3);
    EXPECT_EQ(read_pixels(result[0]), expected);
}

TEST(ScaleImage, SameDimensionsRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        10,
        20,
        30,
        40,
        50,
        60,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 3);

    const auto result = scale_to_fit(img, 2, 3);

    EXPECT_EQ(result.width(), 2);
    EXPECT_EQ(result.height(), 3);
    EXPECT_EQ(read_pixels(result), input);
}

TEST(ScaleImage, ScalesUpWithSameAspectRatio) {
    const auto img = vips::VImage::black(100, 150);

    const auto result = scale_to_fit(img, 200, 300);

    EXPECT_EQ(result.width(), 200);
    EXPECT_EQ(result.height(), 300);
}

TEST(ScaleImage, ScalesDownWithSameAspectRatio) {
    const auto img = vips::VImage::black(200, 300);

    const auto result = scale_to_fit(img, 100, 150);

    EXPECT_EQ(result.width(), 100);
    EXPECT_EQ(result.height(), 150);
}

TEST(ScaleImage, ScalesUpLimitedByWidth) {
    // Width ratio = 2, height ratio = 4.
    const auto img = vips::VImage::black(100, 50);

    const auto result = scale_to_fit(img, 200, 200);

    EXPECT_EQ(result.width(), 200);
    EXPECT_EQ(result.height(), 100);
}

TEST(ScaleImage, ScalesUpLimitedByHeight) {
    // Width ratio = 4, height ratio = 2.
    const auto img = vips::VImage::black(50, 100);

    const auto result = scale_to_fit(img, 200, 200);

    EXPECT_EQ(result.width(), 100);
    EXPECT_EQ(result.height(), 200);
}

TEST(ScaleImage, ScalesDownLimitedByWidth) {
    // Width ratio = 0.25, height ratio = 0.5.
    const auto img = vips::VImage::black(400, 200);

    const auto result = scale_to_fit(img, 100, 100);

    EXPECT_EQ(result.width(), 100);
    EXPECT_EQ(result.height(), 50);
}

TEST(ScaleImage, ScalesDownLimitedByHeight) {
    // Width ratio = 0.5, height ratio = 0.25.
    const auto img = vips::VImage::black(200, 400);

    const auto result = scale_to_fit(img, 100, 100);

    EXPECT_EQ(result.width(), 50);
    EXPECT_EQ(result.height(), 100);
}

TEST(ScaleImage, ScalesDownWhenWiderButShorter) {
    // Width ratio = 0.5, height ratio = 2.
    const auto img = vips::VImage::black(400, 100);

    const auto result = scale_to_fit(img, 200, 200);

    EXPECT_EQ(result.width(), 200);
    EXPECT_EQ(result.height(), 50);
}

TEST(ScaleImage, ScalesDownWhenNarrowerButTaller) {
    // Width ratio = 2, height ratio = 0.5.
    const auto img = vips::VImage::black(100, 400);

    const auto result = scale_to_fit(img, 200, 200);

    EXPECT_EQ(result.width(), 50);
    EXPECT_EQ(result.height(), 200);
}

TEST(PrepareOutputImage, AllDisabledRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        10,
        20,
        30,
        40,
        50,
        60,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 3);

    auto settings = ProcessingSettings{};
    settings.scale_pages = false;
    settings.quantize_pages = false;

    const auto result = prepare_output_image(img, settings, false);

    EXPECT_EQ(result.width(), 2);
    EXPECT_EQ(result.height(), 3);
    EXPECT_EQ(read_pixels(result), input);
}

class PrepareOutputImageQuantization
    : public ::testing::TestWithParam<BitDepth> {
  protected:
    ProcessingSettings settings() const {
        auto settings = ProcessingSettings{};
        settings.scale_pages = false;
        settings.quantize_pages = true;
        settings.bit_depth = GetParam();
        return settings;
    }

    std::size_t max_colours() const {
        return std::size_t{1} << static_cast<int>(GetParam());
    }
};

TEST_P(PrepareOutputImageQuantization, LimitsColourCount) {
    const auto result
        = prepare_output_image(full_range_gradient(), settings(), false);

    EXPECT_LE(count_distinct_pixels(result), max_colours());
}

INSTANTIATE_TEST_SUITE_P(
    BitDepths,
    PrepareOutputImageQuantization,
    ::testing::Values(BitDepth::ONE, BitDepth::TWO, BitDepth::FOUR),
    [](const ::testing::TestParamInfo<BitDepth> &info) {
        return std::format("BitDepth{}", static_cast<int>(info.param));
    }
);

TEST(PrepareOutputImage, QuantizesBeforeStretchingContrast) {
    auto settings = ProcessingSettings{};
    settings.scale_pages = false;
    settings.quantize_pages = true;
    settings.bit_depth = BitDepth::FOUR;

    const auto result
        = prepare_output_image(full_range_gradient(), settings, true);

    EXPECT_EQ(result.min(), 0.0);
    EXPECT_EQ(result.max(), 255.0);
}

class ProcessInputPage : public ::testing::Test {
  protected:
    void SetUp() override {
        output_dir_
            = std::filesystem::temp_directory_path()
            / std::format("comicpress_test_{:x}", std::random_device{}());
        std::filesystem::create_directories(output_dir_);
    }

    void TearDown() override {
        std::filesystem::remove_all(output_dir_);
    }

    PageTask make_task() const {
        auto task = PageTask{};
        task.document.output_temp_image_dir = output_dir_;
        task.page.output_image_path_prefix = "page";
        task.processing_settings.image_format = ImageFormat::PNG;
        return task;
    }

    void process(const vips::VImage &img, const PageTask &task) {
        process_input_page(img, task, logger_);
    }

    vips::VImage load_output(const std::string &file_name) const {
        return vips::VImage::new_from_file(
            (output_dir_ / file_name).string().c_str()
        );
    }

    std::filesystem::path output_dir_;
    std::vector<std::string> log_messages_;

  private:
    std::function<void(const std::string &)> logger_
        = [this](const std::string &message) {
              log_messages_.push_back(message);
          };
};

TEST_F(ProcessInputPage, WritesToNestedPath) {
    auto task = make_task();
    task.page.output_image_path_prefix = "chapter 1/page";

    process(vips::VImage::black(8, 8), task);

    EXPECT_TRUE(std::filesystem::exists(output_dir_ / "chapter 1/page.png"));
    EXPECT_EQ(log_messages_, std::vector<std::string>{});
}

TEST_F(ProcessInputPage, StretchesGreyscalePage) {
    const auto img
        = solid_srgb(8, 4, {50, 50, 50})
              .join(solid_srgb(8, 4, {200, 200, 200}), VIPS_DIRECTION_VERTICAL);
    auto task = make_task();
    task.processing_settings.stretch_page_contrast = true;

    process(img, task);

    const auto output = load_output("page.png");
    EXPECT_EQ(output.min(), 0.0);
    EXPECT_EQ(output.max(), 255.0);
    EXPECT_EQ(log_messages_, std::vector<std::string>{});
}

TEST_F(ProcessInputPage, DoesNotStretchColourPage) {
    const auto img
        = solid_srgb(8, 4, {255, 255, 0})
              .join(solid_srgb(8, 4, {0, 0, 128}), VIPS_DIRECTION_VERTICAL);
    const auto greyscale = img.colourspace(VIPS_INTERPRETATION_B_W);
    auto task = make_task();
    task.processing_settings.convert_pages_to_greyscale = true;
    task.processing_settings.stretch_page_contrast = true;

    process(img, task);

    const auto output = load_output("page.png");
    EXPECT_EQ(output.bands(), 1);
    EXPECT_EQ(output.min(), greyscale.min());
    EXPECT_EQ(output.max(), greyscale.max());
    EXPECT_EQ(log_messages_, std::vector<std::string>{});
}

TEST_F(ProcessInputPage, RotatesSpread) {
    auto task = make_task();
    task.processing_settings.double_page_spread_action
        = DoublePageSpreadActions::ROTATE;
    task.processing_settings.rotation_direction = RotationDirection::CLOCKWISE;
    task.processing_settings.page_width = 100;
    task.processing_settings.page_height = 200;

    process(vips::VImage::black(30, 10), task);

    const auto output = load_output("page.png");
    EXPECT_EQ(output.width(), 10);
    EXPECT_EQ(output.height(), 30);
    EXPECT_EQ(log_messages_, std::vector<std::string>{});
}

TEST_F(ProcessInputPage, ScalesPage) {
    auto task = make_task();
    task.processing_settings.scale_pages = true;
    task.processing_settings.page_width = 100;
    task.processing_settings.page_height = 200;

    process(vips::VImage::black(10, 20), task);

    const auto output = load_output("page.png");
    EXPECT_EQ(output.width(), 100);
    EXPECT_EQ(output.height(), 200);
    EXPECT_EQ(log_messages_, std::vector<std::string>{});
}

TEST_F(ProcessInputPage, PngKeepsQuantizedColours) {
    const auto img = full_range_gradient();
    auto task = make_task();
    task.processing_settings.quantize_pages = true;
    task.processing_settings.bit_depth = BitDepth::FOUR;
    const auto expected
        = prepare_output_image(img, task.processing_settings, false);

    process(img, task);

    const auto output = load_output("page.png");
    EXPECT_EQ(output.bands(), expected.bands());
    EXPECT_EQ(read_pixels(output), read_pixels(expected));
    EXPECT_EQ(log_messages_, std::vector<std::string>{});
}

TEST_F(ProcessInputPage, LogsVipsErrors) {
    std::filesystem::create_directory(output_dir_ / "page.png");

    process(vips::VImage::black(8, 8), make_task());

    EXPECT_EQ(log_messages_.size(), 1u);
}

struct OutputFormat {
    ImageFormat format;
    std::string extension;
};

class ProcessInputPageFormats
    : public ProcessInputPage,
      public ::testing::WithParamInterface<OutputFormat> {};

TEST_P(ProcessInputPageFormats, SavesFormat) {
    auto task = make_task();
    task.processing_settings.image_format = GetParam().format;
    task.processing_settings.quality = 90;
    task.processing_settings.compression_effort = 1;

    process(vips::VImage::black(8, 8), task);

    const auto output = load_output("page." + GetParam().extension);
    EXPECT_EQ(output.width(), 8);
    EXPECT_EQ(output.height(), 8);
    EXPECT_EQ(log_messages_, std::vector<std::string>{});
}

INSTANTIATE_TEST_SUITE_P(
    Formats,
    ProcessInputPageFormats,
    ::testing::Values(
        OutputFormat{ImageFormat::PNG, "png"},
        OutputFormat{ImageFormat::JPEG, "jpg"},
        OutputFormat{ImageFormat::WEBP, "webp"},
        OutputFormat{ImageFormat::AVIF, "avif"},
        OutputFormat{ImageFormat::JPEG_XL, "jxl"}
    ),
    [](const ::testing::TestParamInfo<OutputFormat> &info) {
        return info.param.extension;
    }
);
