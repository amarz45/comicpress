#include <gtest/gtest.h>

#include <algorithm>
#include <span>
#include <vector>
#include <vips/vips8>

#include "processing.hpp"

namespace {
class VipsEnvironment : public ::testing::Environment {
public:
    void SetUp() override {
        ASSERT_EQ(VIPS_INIT("processing_test"), 0);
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
    const auto size = static_cast<size_t>(mem.width()) * mem.height()
                    * mem.bands();
    const auto *data = static_cast<const unsigned char *>(mem.data());
    auto out = std::vector<unsigned char>(size);
    std::ranges::copy(std::span(data, size), out.begin());
    return out;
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
        0, 64,
        128, 255,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), input);
}

TEST(StretchImageContrast, AllBlackRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        0, 0,
        0, 0,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), input);
}

TEST(StretchImageContrast, AllWhiteRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        255, 255,
        255, 255,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), input);
}

TEST(StretchImageContrast, StretchesWithinMaxFactor) {
    // Range = 150, factor = 255 / 150 = 1.7 <= 2.0.
    const auto input = std::vector<unsigned char>{
        50, 100,
        150, 200,
    };
    const auto expected = std::vector<unsigned char>{
        0, 85,
        170, 255,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), expected);
}

TEST(StretchImageContrast, DoesNotStretchBeyondMaxFactor) {
    // Range = 127, factor = 255 / 127 > 2.0.
    const auto input = std::vector<unsigned char>{
        50, 100,
        150, 177,
    };
    const auto img = vimage_from_greyscale_pixels(input, 2, 2);

    const auto result = stretch_image_contrast(img, 2.0);

    EXPECT_EQ(read_pixels(result), input);
}

TEST(PrepareSpreadPages, ActionNoneNonSpreadRemainsUnchanged) {
    const auto input = std::vector<unsigned char>{
        1, 2,
        3, 4,
        5, 6,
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
        1, 2, 3,
        4, 5, 6,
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
        1, 2,
        3, 4,
        5, 6,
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
        1, 2, 3,
        4, 5, 6,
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
        1, 2, 3,
        4, 5, 6,
    };
    const auto expected = std::vector<unsigned char>{
        4, 1,
        5, 2,
        6, 3,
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
        1, 2, 3,
        4, 5, 6,
    };
    const auto expected = std::vector<unsigned char>{
        3, 6,
        2, 5,
        1, 4,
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
        10, 20,
        30, 40,
        50, 60,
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
