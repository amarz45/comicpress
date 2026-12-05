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
