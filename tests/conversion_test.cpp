#include "conversion.hpp"
#include "fake_worker.hpp"
#include <QDir>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>
#include <QtEnvironmentVariables>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <ios>
#include <iterator>
#include <map>
#include <print>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    testing::InitGoogleTest(&argc, argv);
    const auto app = QCoreApplication(argc, argv);
    return RUN_ALL_TESTS();
}

struct Started {
    bool operator==(const Started &) const = default;
    const int pages_total;
};
static void PrintTo(const Started &e, std::ostream *os) {
    *os << "pages_total" << e.pages_total;
}

struct FileStarted {
    bool operator==(const FileStarted &) const = default;
    const fs::path source;
    const std::string output_filename;
    const int pages_total;
};
static void PrintTo(const FileStarted &e, std::ostream *os) {
    *os << "source: " << e.source << ", output_filename: " << e.output_filename
        << ", pages_total: " << e.pages_total;
}

struct PageFinished {
    bool operator==(const PageFinished &) const = default;
    const fs::path source;
    const int pages_done;
};
static void PrintTo(const PageFinished &e, std::ostream *os) {
    *os << "source: " << e.source << ", pages_done: " << e.pages_done;
}

struct FileFinished {
    bool operator==(const FileFinished &) const = default;
    const fs::path source;
};
static void PrintTo(const FileFinished &e, std::ostream *os) {
    *os << "source: " << e.source;
}

struct Finished {
    bool operator==(const Finished &) const = default;
    const bool ok;
};
static void PrintTo(const Finished &e, std::ostream *os) {
    *os << "ok: " << (e.ok ? "true" : "false");
}

using State
    = std::variant<Started, FileStarted, PageFinished, FileFinished, Finished>;
using StateSequence = std::vector<State>;

template <class... Ts>
struct overloaded : Ts... {
    using Ts::operator()...;
};

class TestConversionListener : public ConversionListener {
  public:
    StateSequence state_sequence;
    std::vector<std::string> log_messages;

    TestConversionListener(QEventLoop &loop) : loop_(loop) {
    }

    void started(int pages_total) override {
        state_sequence.push_back(Started{.pages_total = pages_total});
    }
    void file_started(
        const fs::path &source,
        const std::string &output_filename,
        int pages_total
    ) override {
        state_sequence.push_back(
            FileStarted{
                .source = source,
                .output_filename = output_filename,
                .pages_total = pages_total
            }
        );
    }
    void page_finished(const fs::path &source, int pages_done) override {
        state_sequence.push_back(
            PageFinished{.source = source, .pages_done = pages_done}
        );
    }
    void file_finished(const fs::path &source) override {
        state_sequence.push_back(FileFinished{.source = source});
    }
    void log(const std::string &message) override {
        log_messages.push_back(message);
        std::println(stderr, "LOG: {}", message);
    }
    void finished(bool ok) override {
        loop_.quit();
        state_sequence.push_back(Finished{.ok = ok});
    }

  private:
    QEventLoop &loop_;
};

// Maps each output archive's filename to the sorted names of its entries.
using OutputArchives = std::map<std::string, std::vector<std::string>>;

static std::string output_page(const std::string &base_name) {
    return base_name + fake_worker::OUTPUT_EXTENSION;
}

static std::string read_file(const fs::path &path) {
    auto stream = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator(stream), {}};
}

class ConversionTest : public testing::Test {
  protected:
    fs::path temp_dir_;
    fs::path input_dir_;
    fs::path output_dir_;
    QEventLoop event_loop_;
    TestConversionListener listener_{event_loop_};

    ConversionTest() {
        temp_dir_ = QDir(q_temp_dir_.path()).filesystemPath();
        input_dir_ = temp_dir_ / "input";
        fs::create_directory(input_dir_);
        output_dir_ = temp_dir_ / "output";
    }

    static void create_archive(
        const fs::path &archive_path, const std::vector<const char *> &filenames
    ) {
        auto writer = ArchiveWriter(archive_path);
        for (const auto &f : filenames) {
            writer.add_file(f, std::string{});
        }
        writer.close();
    }

    OutputArchives read_output_archives() const {
        // The conversion writes into a timestamped folder in the output dir.
        auto run_dirs = std::vector<fs::path>{};
        for (const auto &entry : fs::directory_iterator(output_dir_)) {
            run_dirs.push_back(entry.path());
        }
        if (run_dirs.size() != 1) {
            ADD_FAILURE() << "Expected 1 folder in the output dir, found "
                          << run_dirs.size();
            return {};
        }

        auto archives = OutputArchives{};
        for (const auto &entry : fs::directory_iterator(run_dirs.front())) {
            archives.emplace(
                entry.path().filename().string(),
                read_archive_filenames(entry.path())
            );
        }
        return archives;
    }

    void run_conversion(
        ConversionRequest request,
        QString worker_path = qEnvironmentVariable("FAKE_WORKER_PATH")
    ) {
        ASSERT_FALSE(worker_path.isEmpty());

        auto conversion
            = Conversion(std::move(request), listener_, std::move(worker_path));

        // Run the conversion in the beginning of the event loop instead of
        // immediately since the listener can quit the event loop early.
        QTimer::singleShot(0, &event_loop_, [&] { conversion.start(); });

        event_loop_.exec();
    }

  private:
    // The Qt temp dir is its own stored field for life time.
    QTemporaryDir q_temp_dir_;

    // Sorted since the order of the entries in an output archive is
    // unspecified.
    static std::vector<std::string>
    read_archive_filenames(const fs::path &archive_path) {
        auto reader = ArchiveReader::open(archive_path);
        if (!reader) {
            ADD_FAILURE() << "Failed to open " << archive_path << ": "
                          << reader.error();
            return {};
        }

        auto filenames = std::vector<std::string>{};
        while (true) {
            auto [entry, status] = reader->next();
            if (status == ArchiveReadStatus::Eof) {
                break;
            }
            filenames.emplace_back(entry.pathname());
        }
        std::ranges::sort(filenames);
        return filenames;
    }
};

TEST_F(ConversionTest, OneCbzWithOnePage) {
    const auto input_file = input_dir_ / "1.cbz";
    create_archive(input_file, {"1.png"});

    auto request = ConversionRequest{
        .input_files = {input_file},
        .output_dir = output_dir_,
        .output_format = OutputFormat::CBZ,
        .processing_settings = ProcessingSettings{},
        .num_workers = 1,
    };
    run_conversion(std::move(request));

    ASSERT_EQ(
        listener_.state_sequence,
        (StateSequence{
            Started{.pages_total = 1},
            FileStarted{
                .source = input_file,
                .output_filename = "1.cbz",
                .pages_total = 1
            },
            PageFinished{.source = input_file, .pages_done = 1},
            FileFinished{.source = input_file},
            Finished{.ok = true},
        })
    );
    ASSERT_TRUE(listener_.log_messages.empty());
    ASSERT_EQ(
        read_output_archives(), (OutputArchives{{"1.cbz", {output_page("1")}}})
    );
}

TEST_F(ConversionTest, TwoWorkersAndSeveralCbzsWithSeveralPages) {
    // The files have the same name, with a dot that isn't part of the
    // extension.
    fs::create_directory(input_dir_ / "a");
    const auto input_file_1 = input_dir_ / "a" / "Vol.1.cbz";
    create_archive(input_file_1, {"1.png", "2.png"});

    fs::create_directory(input_dir_ / "b");
    const auto input_file_2 = input_dir_ / "b" / "Vol.1.cbz";
    create_archive(input_file_2, {"1.jxl", "2.webp", "3.jpg"});

    auto request = ConversionRequest{
        .input_files = {input_file_1, input_file_2},
        .output_dir = output_dir_,
        .output_format = OutputFormat::CBZ,
        .processing_settings = ProcessingSettings{},
        .num_workers = 2,
    };
    run_conversion(std::move(request));

    const auto &state_sequence = listener_.state_sequence;
    ASSERT_TRUE(state_sequence.size() >= 2);
    ASSERT_EQ(state_sequence[0], State{Started{.pages_total = 5}});

    auto state_sequence_map = std::unordered_map<fs::path, StateSequence>{};
    for (const auto &state :
         std::span(state_sequence.begin() + 1, state_sequence.end() - 1)) {
        std::visit(
            overloaded{
                [&](const FileStarted &v) {
                    state_sequence_map[v.source].push_back(v);
                },
                [&](const PageFinished &v) {
                    state_sequence_map[v.source].push_back(v);
                },
                [&](const FileFinished &v) {
                    state_sequence_map[v.source].push_back(v);
                },
                [&](const Started &) {
                    ADD_FAILURE() << "Started in the middle of the sequence";
                },
                [&](const Finished &) {
                    ADD_FAILURE() << "Finished in the middle of the sequence";
                },
            },
            state
        );
    }

    ASSERT_EQ(
        state_sequence_map.at(input_file_1),
        (StateSequence{
            FileStarted{
                .source = input_file_1,
                .output_filename = "a_Vol.1.cbz",
                .pages_total = 2
            },
            PageFinished{.source = input_file_1, .pages_done = 1},
            PageFinished{.source = input_file_1, .pages_done = 2},
            FileFinished{.source = input_file_1},
        })
    );

    ASSERT_EQ(
        state_sequence_map.at(input_file_2),
        (StateSequence{
            FileStarted{
                .source = input_file_2,
                .output_filename = "b_Vol.1.cbz",
                .pages_total = 3
            },
            PageFinished{.source = input_file_2, .pages_done = 1},
            PageFinished{.source = input_file_2, .pages_done = 2},
            PageFinished{.source = input_file_2, .pages_done = 3},
            FileFinished{.source = input_file_2},
        })
    );

    ASSERT_EQ(state_sequence.back(), State{Finished{.ok = true}});
    ASSERT_TRUE(listener_.log_messages.empty());
    ASSERT_EQ(
        read_output_archives(),
        (OutputArchives{
            {"a_Vol.1.cbz", {output_page("1"), output_page("2")}},
            {"b_Vol.1.cbz",
             {output_page("1"), output_page("2"), output_page("3")}},
        })
    );
}

TEST_F(ConversionTest, FailedToStartProcessStopsConversion) {
    const auto input_file_1 = input_dir_ / "1.cbz";
    create_archive(input_file_1, {"1.png", "2.png"});

    const auto input_file_2 = input_dir_ / "2.cbz";
    create_archive(input_file_2, {"1.jxl", "2.webp", "3.jpg"});

    auto request = ConversionRequest{
        .input_files = {input_file_1, input_file_2},
        .output_dir = output_dir_,
        .output_format = OutputFormat::CBZ,
        .processing_settings = ProcessingSettings{},
        .num_workers = 2,
    };
    run_conversion(std::move(request), "/nonexistent/worker/path");

    ASSERT_EQ(
        listener_.state_sequence,
        (StateSequence{
            Started{.pages_total = 5},
            FileStarted{
                .source = input_file_1,
                .output_filename = "1.cbz",
                .pages_total = 2
            },
            Finished{.ok = false},
        })
    );
    ASSERT_EQ(listener_.log_messages.size(), 1);
    ASSERT_EQ(read_output_archives(), OutputArchives{});
}

TEST_F(ConversionTest, MissingFileAndWorkerCrashAreSkipped) {
    const auto input_file = input_dir_ / "1.cbz";
    create_archive(input_file, {fake_worker::CRASH_PAGE, "2.png"});

    auto request = ConversionRequest{
        .input_files = {input_dir_ / "missing.cbz", input_file},
        .output_dir = output_dir_,
        .output_format = OutputFormat::CBZ,
        .processing_settings = ProcessingSettings{},
        .num_workers = 1,
    };
    run_conversion(std::move(request));

    ASSERT_EQ(
        listener_.state_sequence,
        (StateSequence{
            Started{.pages_total = 2},
            FileStarted{
                .source = input_file,
                .output_filename = "1.cbz",
                .pages_total = 2
            },
            PageFinished{.source = input_file, .pages_done = 1},
            PageFinished{.source = input_file, .pages_done = 2},
            FileFinished{.source = input_file},
            Finished{.ok = false},
        })
    );
    ASSERT_EQ(listener_.log_messages.size(), 2);
    ASSERT_EQ(
        read_output_archives(), (OutputArchives{{"1.cbz", {output_page("1")}}})
    );
}

TEST_F(ConversionTest, EveryPageCrashingLeavesNoArchive) {
    const auto input_file = input_dir_ / "1.cbz";
    create_archive(input_file, {fake_worker::CRASH_PAGE});

    run_conversion({
        .input_files = {input_file},
        .output_dir = output_dir_,
        .output_format = OutputFormat::CBZ,
        .processing_settings = ProcessingSettings{},
        .num_workers = 1,
    });

    ASSERT_EQ(listener_.state_sequence.back(), State{Finished{.ok = false}});
    ASSERT_EQ(listener_.log_messages.size(), 2);
    ASSERT_EQ(read_output_archives(), OutputArchives{});
}

TEST_F(ConversionTest, NoPagesFinishesWithoutStarting) {
    const auto empty_file = input_dir_ / "empty.cbz";
    create_archive(empty_file, {});

    run_conversion({
        .input_files = {input_dir_ / "missing.cbz", empty_file},
        .output_dir = output_dir_,
        .output_format = OutputFormat::CBZ,
        .processing_settings = ProcessingSettings{},
        .num_workers = 1,
    });

    ASSERT_EQ(listener_.state_sequence, StateSequence{Finished{.ok = false}});
    ASSERT_EQ(listener_.log_messages.size(), 3);
}

TEST_F(ConversionTest, PageWithInvalidUtf8NameIsSkipped) {
    const auto input_file = input_dir_ / "1.cbz";
    create_archive(input_file, {"1.png", "XX.png", "3.png"});

    // Replace every copy of the placeholder with a Shift-JIS character of the
    // same size.
    auto bytes = read_file(input_file);
    for (auto i = bytes.find("XX"); i != std::string::npos;
         i = bytes.find("XX")) {
        bytes.replace(i, 2, "\x95\x5c");
    }
    std::ofstream(input_file, std::ios::binary) << bytes;

    run_conversion({
        .input_files = {input_file},
        .output_dir = output_dir_,
        .output_format = OutputFormat::CBZ,
        .processing_settings = ProcessingSettings{},
        .num_workers = 1,
    });

    ASSERT_EQ(listener_.state_sequence.back(), State{Finished{.ok = false}});
    ASSERT_EQ(listener_.log_messages.size(), 1);
    ASSERT_EQ(
        read_output_archives(),
        (OutputArchives{{"1.cbz", {output_page("1"), output_page("2")}}})
    );
}

TEST_F(ConversionTest, TruncatedArchiveKeepsEarlierPages) {
    const auto input_file = input_dir_ / "1.cbz";
    create_archive(input_file, {"1.png", "2.png", "3.png"});

    // Cut the file off inside the third page's header.
    const auto cut_position = read_file(input_file).find("3.png");
    ASSERT_NE(cut_position, std::string::npos);
    fs::resize_file(input_file, cut_position);

    run_conversion({
        .input_files = {input_file},
        .output_dir = output_dir_,
        .output_format = OutputFormat::CBZ,
        .processing_settings = ProcessingSettings{},
        .num_workers = 1,
    });

    ASSERT_EQ(listener_.state_sequence.back(), State{Finished{.ok = false}});
    ASSERT_EQ(listener_.log_messages.size(), 1);
    ASSERT_EQ(
        read_output_archives(),
        (OutputArchives{{"1.cbz", {output_page("1"), output_page("2")}}})
    );
}
