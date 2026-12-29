#include "unique_names.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <gtest/gtest.h>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

using Paths = std::vector<fs::path>;
using Names = std::vector<std::string>;

static bool are_all_unique(const Names &names) {
    return std::set(names.begin(), names.end()).size() == names.size();
}

static Names to_lowercase(Names names) {
    for (auto &name : names) {
        std::ranges::transform(name, name.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
    }
    return names;
}

TEST(UniqueNamesForDisplay, NoPaths) {
    EXPECT_EQ(unique_names::for_display(Paths{}), Names{});
}

TEST(UniqueNamesForDisplay, OnePath) {
    const auto paths = Paths{"/a/b/1.cbz"};
    EXPECT_EQ(unique_names::for_display(paths), Names{"1.cbz"});
}

TEST(UniqueNamesForDisplay, DifferentNamesHaveNoParents) {
    const auto paths = Paths{"/a/1.cbz", "/b/2.cbz"};
    EXPECT_EQ(unique_names::for_display(paths), (Names{"1.cbz", "2.cbz"}));
}

TEST(UniqueNamesForDisplay, DifferentExtensionsHaveNoParents) {
    const auto paths = Paths{"/a/1.cbz", "/b/1.pdf"};
    EXPECT_EQ(unique_names::for_display(paths), (Names{"1.cbz", "1.pdf"}));
}

TEST(UniqueNamesForDisplay, NameStartingWithAnotherNameIsDifferent) {
    const auto paths = Paths{"/a/Comic.cbz", "/b/Comic 2.cbz"};
    EXPECT_EQ(
        unique_names::for_display(paths), (Names{"Comic.cbz", "Comic 2.cbz"})
    );
}

TEST(UniqueNamesForDisplay, SameNameAddsOneParent) {
    const auto paths = Paths{"/x/a/1.cbz", "/x/b/1.cbz"};
    EXPECT_EQ(unique_names::for_display(paths), (Names{"a/1.cbz", "b/1.cbz"}));
}

TEST(UniqueNamesForDisplay, SameParentAddsAnotherParent) {
    const auto paths = Paths{"/x/a/1.cbz", "/y/a/1.cbz"};
    EXPECT_EQ(
        unique_names::for_display(paths), (Names{"x/a/1.cbz", "y/a/1.cbz"})
    );
}

// Each path only gets as many parents as it needs, even if another path with
// the same name needs more.
TEST(UniqueNamesForDisplay, PathsCanHaveDifferentNumbersOfParents) {
    const auto paths = Paths{"/x/a/1.cbz", "/y/a/1.cbz", "/z/b/1.cbz"};
    EXPECT_EQ(
        unique_names::for_display(paths),
        (Names{"x/a/1.cbz", "y/a/1.cbz", "b/1.cbz"})
    );
}

// The first path runs out of parents before it differs from the second.
TEST(UniqueNamesForDisplay, PathWithoutParents) {
    const auto paths = Paths{"/1.cbz", "/a/1.cbz"};
    EXPECT_EQ(unique_names::for_display(paths), (Names{"1.cbz", "a/1.cbz"}));
}

TEST(UniqueNamesForDisplay, IdenticalPathsKeepAllParents) {
    const auto paths = Paths{"/a/b/1.cbz", "/a/b/1.cbz"};
    EXPECT_EQ(
        unique_names::for_display(paths), (Names{"a/b/1.cbz", "a/b/1.cbz"})
    );
}

TEST(UniqueNamesForDisplay, KeepsInputOrder) {
    const auto paths = Paths{
        "/d/1.cbz",
        "/z/3.cbz",
        "/a/b/1.cbz",
        "/z/c/2.cbz",
    };
    EXPECT_EQ(
        unique_names::for_display(paths),
        (Names{"d/1.cbz", "3.cbz", "b/1.cbz", "2.cbz"})
    );
}

// The second path needs more parents because of the third one than because of
// the first one.
TEST(UniqueNamesForDisplay, LaterPathCanNeedMoreParents) {
    const auto paths = Paths{"/z/a/1.cbz", "/x/b/1.cbz", "/y/b/1.cbz"};
    EXPECT_EQ(
        unique_names::for_display(paths),
        (Names{"a/1.cbz", "x/b/1.cbz", "y/b/1.cbz"})
    );
}

TEST(UniqueNamesForDisplay, IgnoresCaseOfNames) {
    const auto lowercase_first = Paths{"/a/comic.cbz", "/b/Comic.cbz"};
    EXPECT_EQ(
        unique_names::for_display(lowercase_first),
        (Names{"a/comic.cbz", "b/Comic.cbz"})
    );

    const auto uppercase_first = Paths{"/a/Comic.cbz", "/b/comic.cbz"};
    EXPECT_EQ(
        unique_names::for_display(uppercase_first),
        (Names{"a/Comic.cbz", "b/comic.cbz"})
    );
}

TEST(UniqueNamesForDisplay, IgnoresCaseOfParents) {
    const auto paths = Paths{"/x/A/1.cbz", "/y/a/1.cbz"};
    EXPECT_EQ(
        unique_names::for_display(paths), (Names{"x/A/1.cbz", "y/a/1.cbz"})
    );
}

// A case-sensitive sort would put `Dune.cbz` between the other two.
TEST(UniqueNamesForDisplay, IgnoresCaseWithAnotherNameInBetween) {
    const auto paths = Paths{"/a/Comic.cbz", "/b/Dune.cbz", "/c/comic.cbz"};
    EXPECT_EQ(
        unique_names::for_display(paths),
        (Names{"a/Comic.cbz", "Dune.cbz", "c/comic.cbz"})
    );
}

TEST(UniqueNamesForDisplay, IgnoresCaseOfNonAsciiLetters) {
    const auto paths = Paths{u8"/a/Élan.cbz", u8"/b/élan.cbz"};
    EXPECT_EQ(
        unique_names::for_display(paths), (Names{"a/Élan.cbz", "b/élan.cbz"})
    );
}

TEST(UniqueNamesForDisplay, KeepsNonAsciiNames) {
    const auto paths = Paths{u8"/漫画/進撃.cbz", u8"/本/進撃.cbz"};
    EXPECT_EQ(
        unique_names::for_display(paths),
        (Names{"漫画/進撃.cbz", "本/進撃.cbz"})
    );
}

TEST(UniqueNamesForOutput, NoPaths) {
    EXPECT_EQ(unique_names::for_output(Paths{}), Names{});
}

TEST(UniqueNamesForOutput, OnePath) {
    const auto paths = Paths{"/a/b/1.cbz"};
    EXPECT_EQ(unique_names::for_output(paths), Names{"1"});
}

TEST(UniqueNamesForOutput, SameNameAddsParents) {
    const auto paths = Paths{"/x/a/1.cbz", "/y/a/1.cbz", "/z/b/1.cbz"};
    EXPECT_EQ(
        unique_names::for_output(paths), (Names{"x_a_1", "y_a_1", "b_1"})
    );
}

TEST(UniqueNamesForOutput, DifferentExtensionsInSameDirectory) {
    const auto paths = Paths{"/a/1.cbz", "/a/1.pdf", "/a/1.cbr"};
    EXPECT_EQ(
        unique_names::for_output(paths, "_from_"),
        (Names{"1_from_cbz", "1_from_pdf", "1_from_cbr"})
    );
}

TEST(UniqueNamesForOutput, DifferentExtensionsInDifferentDirectories) {
    const auto paths = Paths{"/a/1.cbz", "/b/1.pdf"};
    EXPECT_EQ(
        unique_names::for_output(paths, "_from_"),
        (Names{"1_from_cbz", "1_from_pdf"})
    );
}

TEST(UniqueNamesForOutput, SameNamesAndExtensionsInTwoDirectories) {
    const auto paths = Paths{"/a/1.cbz", "/a/1.pdf", "/b/1.cbz", "/b/1.pdf"};
    EXPECT_EQ(
        unique_names::for_output(paths, "_from_"),
        (Names{"a_1_from_cbz", "a_1_from_pdf", "b_1_from_cbz", "b_1_from_pdf"})
    );
}

TEST(UniqueNamesForOutput, OnlyCollidingNamesHaveExtension) {
    const auto paths = Paths{"/a/1.cbz", "/a/2.cbz", "/a/1.pdf"};
    EXPECT_EQ(
        unique_names::for_output(paths, "_from_"),
        (Names{"1_from_cbz", "2", "1_from_pdf"})
    );
}

TEST(UniqueNamesForOutput, OnlyRemovesLastExtension) {
    const auto paths = Paths{"/a/Comic Vol.1.cbz", "/a/Comic Vol.2.cbz"};
    EXPECT_EQ(
        unique_names::for_output(paths), (Names{"Comic Vol.1", "Comic Vol.2"})
    );
}

TEST(UniqueNamesForOutput, KeepsDotsInDirectories) {
    const auto paths = Paths{"/Vol.1/1.cbz", "/Vol.2/1.cbz"};
    EXPECT_EQ(unique_names::for_output(paths), (Names{"Vol.1_1", "Vol.2_1"}));
}

TEST(UniqueNamesForOutput, KeepsInputOrder) {
    const auto paths = Paths{"/b/1.pdf", "/z/2.cbz", "/a/1.cbz", "/a/1.pdf"};
    EXPECT_EQ(unique_names::for_output(paths), (Names{"b_1", "2", "1", "a_1"}));
}

TEST(UniqueNamesForOutput, JoinedNameMatchesAnotherFilename) {
    const auto paths = Paths{"/a/1.cbz", "/b/1.cbz", "/c/a_1.cbz"};
    EXPECT_TRUE(are_all_unique(unique_names::for_output(paths)));
}

// The last file could be the output of an earlier conversion.
TEST(UniqueNamesForOutput, AddedExtensionMatchesAnotherFilename) {
    const auto paths = Paths{"/a/1.cbz", "/a/1.pdf", "/a/1_from_cbz.cbz"};
    EXPECT_TRUE(are_all_unique(unique_names::for_output(paths, "_from_")));
}

// Windows ignores case in filenames.
TEST(UniqueNamesForOutput, NamesDifferOnlyByCase) {
    const auto paths = Paths{"/a/Comic.cbz", "/b/comic.cbz"};
    EXPECT_TRUE(are_all_unique(to_lowercase(unique_names::for_output(paths))));
}

TEST(UniqueNamesForOutput, DifferentExtensionsIgnoreCase) {
    const auto paths = Paths{"/a/Comic.cbz", "/a/comic.pdf"};
    EXPECT_EQ(
        unique_names::for_output(paths, "_from_"),
        (Names{"Comic_from_cbz", "comic_from_pdf"})
    );
}

// Possible on Linux, but not once the files are copied to an e-reader.
TEST(UniqueNamesForOutput, NamesInSameDirectoryDifferOnlyByCase) {
    const auto uppercase_first = Paths{"/a/Comic.cbz", "/a/comic.cbz"};
    EXPECT_TRUE(
        are_all_unique(to_lowercase(unique_names::for_output(uppercase_first)))
    );

    const auto lowercase_first = Paths{"/a/comic.cbz", "/a/Comic.cbz"};
    EXPECT_TRUE(
        are_all_unique(to_lowercase(unique_names::for_output(lowercase_first)))
    );
}

TEST(UniqueNamesForOutput, MoreThanTwoIdenticalPaths) {
    const auto paths = Paths{"/a/1.cbz", "/a/1.cbz", "/a/1.cbz"};
    EXPECT_TRUE(are_all_unique(unique_names::for_output(paths)));
}

// Numbering the second path gives it the name of the third one.
TEST(UniqueNamesForOutput, AddedNumberMatchesAnotherFilename) {
    const auto paths = Paths{"/a/1.cbz", "/a/1.cbz", "/b/a_1_from_cbz_2.cbz"};
    EXPECT_TRUE(are_all_unique(unique_names::for_output(paths, "_from_")));
}

TEST(UniqueNamesForOutput, JapaneseNames) {
    const auto different_parents
        = Paths{u8"/漫画/進撃の巨人.cbz", u8"/本/進撃の巨人.cbz"};
    EXPECT_EQ(
        unique_names::for_output(different_parents),
        (Names{"漫画_進撃の巨人", "本_進撃の巨人"})
    );

    const auto different_extensions
        = Paths{u8"/漫画/進撃の巨人.cbz", u8"/漫画/進撃の巨人.pdf"};
    EXPECT_EQ(
        unique_names::for_output(different_extensions, "_from_"),
        (Names{"進撃の巨人_from_cbz", "進撃の巨人_from_pdf"})
    );
}

TEST(UniqueNamesForOutput, NamesWithoutExtension) {
    const auto paths = Paths{"/a/1", "/a/.cbz"};
    EXPECT_EQ(unique_names::for_output(paths), (Names{"1", ".cbz"}));
}

TEST(UniqueNamesForOutput, OnlyOneNameHasExtension) {
    const auto paths = Paths{"/a/1", "/a/1.cbz"};
    EXPECT_TRUE(are_all_unique(unique_names::for_output(paths)));
}

#if defined(_WIN32)
TEST(UniqueNamesForOutput, SamePathOnDifferentDrives) {
    const auto paths = Paths{"C:/Manga/1.cbz", "D:/Manga/1.cbz"};
    EXPECT_TRUE(are_all_unique(unique_names::for_output(paths)));
}
#endif
