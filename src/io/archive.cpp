#include <archive.h>
#include <archive_entry.h>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "include/archive.hpp"

namespace fs = std::filesystem;

static constexpr auto UTF8_OPTION = "hdrcharset=UTF-8";

EntryView::EntryView(struct archive_entry *entry) : entry_(entry) {
}

bool EntryView::is_regular_file() {
    return archive_entry_filetype(entry_) == AE_IFREG;
}

auto EntryView::pathname() -> const char * {
    // Get the path name as UTF-8 text.
    const auto *ptr = archive_entry_pathname_utf8(entry_);
    if (ptr != nullptr) {
        return ptr;
    }
    std::abort();
}

bool EntryView::size_is_set() {
    return static_cast<bool>(archive_entry_size_is_set(entry_));
}

la_int64_t EntryView::size() {
    return archive_entry_size(entry_);
}

ArchiveReader::ArchiveReader(Archive &&other) : archive_(std::move(other)) {
}

std::expected<ArchiveReader, std::string>
ArchiveReader::open(const fs::path &path) {
    auto archive = Archive{archive_read_new()};
    if (!archive) {
        throw std::bad_alloc();
    }

    archive_read_support_filter_all(archive.get());
    archive_read_support_format_all(archive.get());

    // Interpret unmarked bytes as UTF-8.
    archive_read_set_options(archive.get(), UTF8_OPTION);

#if defined(_WIN32)
    const auto archive_open
        = archive_read_open_filename_w(archive.get(), path.c_str(), 10240);
#else
    const auto archive_open
        = archive_read_open_filename(archive.get(), path.c_str(), 10240);
#endif

    if (archive_open != ARCHIVE_OK) {
        const auto *const error = archive_error_string(archive.get());
        return std::unexpected(error ? error : "");
    }
    return ArchiveReader(std::move(archive));
}

std::optional<EntryView> ArchiveReader::next() {
    struct archive_entry *entry;
    if (archive_read_next_header(archive_.get(), &entry) == ARCHIVE_OK) {
        return EntryView(entry);
    }
    return std::nullopt;
}

std::expected<size_t, std::string>
ArchiveReader::read_data(void *data, size_t size) {
    const auto bytes_read = archive_read_data(archive_.get(), data, size);
    if (bytes_read < 0) {
        auto *const error = archive_error_string(archive_.get());
        const std::string message = error ? error : "";
        return std::unexpected(message);
    }
    return static_cast<size_t>(bytes_read);
}

void ArchiveReader::close() {
    if (archive_read_close(archive_.get()) == ARCHIVE_FATAL) {
        throw ArchiveError();
    }
}

namespace {
struct EntryDeleter {
    void operator()(struct archive_entry *entry) const noexcept {
        archive_entry_free(entry);
    }
};
} // namespace
using Entry = std::unique_ptr<struct archive_entry, EntryDeleter>;

ArchiveWriter::~ArchiveWriter() {
    archive_.reset();
    auto ec = std::error_code{};
    if (!ok_) {
        fs::remove(path_, ec);
    }
}

void ArchiveWriter::write_header(const char *filename, la_int64_t size) {
    const auto entry = Entry{archive_entry_new()};
    archive_entry_set_pathname_utf8(entry.get(), filename);
    archive_entry_set_size(entry.get(), size);
    archive_entry_set_filetype(entry.get(), AE_IFREG);
    archive_entry_set_perm(entry.get(), 0644);
    if (archive_write_header(archive_.get(), entry.get()) == ARCHIVE_FATAL) {
        throw ArchiveError();
    }
}

ArchiveWriter::ArchiveWriter(fs::path path)
    : archive_(archive_write_new()), path_(std::move(path)) {
    if (!archive_) {
        throw std::bad_alloc();
    }
    archive_write_set_format_zip(archive_.get());

    // Write the bytes as UTF-8.
    archive_write_set_options(archive_.get(), UTF8_OPTION);

#if defined(_WIN32)
    const auto archive_open
        = archive_write_open_filename_w(archive_.get(), path_.c_str());
#else
    const auto archive_open
        = archive_write_open_filename(archive_.get(), path_.c_str());
#endif

    if (archive_open != ARCHIVE_OK) {
        const auto *const error = archive_error_string(archive_.get());
        const auto message = std::string(error ? error : "");
        throw std::runtime_error(message);
    }
}

void ArchiveWriter::set_compression_store() {
    archive_write_zip_set_compression_store(archive_.get());
}

void ArchiveWriter::set_compression_deflate() {
    archive_write_zip_set_compression_deflate(archive_.get());
}

void ArchiveWriter::add_file(
    const char *filename, const std::string &file_contents
) {
    write_header(filename, static_cast<la_int64_t>(file_contents.size()));
    const auto written = archive_write_data(
        archive_.get(), file_contents.data(), file_contents.size()
    );
    if (written == ARCHIVE_FATAL) {
        throw ArchiveError();
    }
}

void ArchiveWriter::add_file(const char *filename, const fs::path &path) {
    write_header(filename, static_cast<la_int64_t>(fs::file_size(path)));
    auto stream = std::ifstream(path, std::ios::binary);
    auto buffer = std::array<char, 8192>{};
    while (stream.good()) {
        stream.read(buffer.data(), sizeof(buffer));
        const auto written = archive_write_data(
            archive_.get(), buffer.data(), static_cast<size_t>(stream.gcount())
        );
        if (written == ARCHIVE_FATAL) {
            throw ArchiveError();
        }
    }
}

void ArchiveWriter::close() {
    if (archive_write_close(archive_.get()) == ARCHIVE_FATAL) {
        throw ArchiveError();
    }
    ok_ = true;
}
