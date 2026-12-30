#include "include/worker_protocol.hpp"
#include "include/task.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <ios>
#include <istream>
#include <optional>
#include <span>
#include <string>

namespace worker_protocol {

using EncodedBytesView = std::span<const std::byte>;
using ObjectBytesView = std::span<const std::byte>;
using SizePrefix = std::size_t;

static void append_bytes(EncodedBytes &out, ObjectBytesView bytes) {
    out.resize(out.size() + bytes.size());
    const auto out_bytes = std::as_writable_bytes(std::span(out));
    std::ranges::copy_backward(bytes, out_bytes.end());
}
static ObjectBytesView consume_bytes(EncodedBytesView &in, std::size_t size) {
    if (size > in.size()) {
        std::abort();
    }

    const auto bytes = in.first(size);
    in = in.subspan(size);
    return bytes;
}

template <typename T>
static void encode_and_append_object(EncodedBytes &out, const T &value) {
    const auto bytes = std::as_bytes(std::span(&value, 1));
    append_bytes(out, bytes);
}
template <typename T>
static T consume_and_decode_object(EncodedBytesView &in) {
    const auto bytes_view = consume_bytes(in, sizeof(T));
    auto bytes = std::array<std::byte, sizeof(T)>{};
    std::ranges::copy(bytes_view, bytes.begin());
    return std::bit_cast<T>(bytes);
}

template <typename CharT>
static void encode_and_append_sized_object(
    EncodedBytes &out, const std::basic_string<CharT> &value
) {
    encode_and_append_object(out, value.size());
    const auto bytes = std::as_bytes(std::span(value));
    append_bytes(out, bytes);
}
template <typename CharT>
static std::basic_string<CharT>
consume_and_decode_sized_object(EncodedBytesView &in) {
    const auto size = consume_and_decode_object<SizePrefix>(in);
    const auto bytes_view = consume_bytes(in, size * sizeof(CharT));

    auto result = std::basic_string<CharT>(size, CharT{});
    const auto writable = std::as_writable_bytes(std::span(result));
    std::ranges::copy(bytes_view, writable.begin());

    return result;
}

static void encode_and_append_field(EncodedBytes &out, const fs::path &path) {
    const auto &native = path.native();
    encode_and_append_sized_object(out, native);
}
static void consume_and_decode_field(EncodedBytesView &in, fs::path &out) {
    out = consume_and_decode_sized_object<fs::path::value_type>(in);
}

static void encode_and_append_field(EncodedBytes &out, const std::string &str) {
    encode_and_append_sized_object(out, str);
}
static void consume_and_decode_field(EncodedBytesView &in, std::string &out) {
    out = consume_and_decode_sized_object<char>(in);
}

static void encode_and_append_field(EncodedBytes &out, int number) {
    encode_and_append_object(out, number);
}
static void consume_and_decode_field(EncodedBytesView &in, int &out) {
    out = consume_and_decode_object<int>(in);
}

static void
encode_and_append_field(EncodedBytes &out, const ProcessingSettings &settings) {
    encode_and_append_object(out, settings);
}
static void
consume_and_decode_field(EncodedBytesView &in, ProcessingSettings &out) {
    out = consume_and_decode_object<ProcessingSettings>(in);
}

EncodedBytes encode_task(const PageTask &task) {
    auto result = EncodedBytes{};
    encode_and_append_object(result, SizePrefix{0});

    for_each_task_field(task, [&](const auto &field) {
        encode_and_append_field(result, field);
    });

    const SizePrefix size = result.size() - sizeof(SizePrefix);
    const auto size_bytes = std::as_bytes(std::span(&size, 1));
    const auto result_bytes = std::as_writable_bytes(std::span(result));
    std::ranges::copy(size_bytes, result_bytes.begin());

    return result;
}

static PageTask decode_task_bytes(EncodedBytesView encoded) {
    auto result = PageTask{};
    for_each_task_field(result, [&](auto &field) {
        consume_and_decode_field(encoded, field);
    });
    if (!encoded.empty()) {
        std::abort();
    }
    return result;
}

std::optional<PageTask> read_task(std::istream &in) {
    auto size_buffer = EncodedBytes(sizeof(SizePrefix), '\0');
    if (!in.read(size_buffer.data(), sizeof(SizePrefix))) {
        if (in.gcount() == 0 && in.eof()) {
            return {}; // done
        }
        std::abort();
    }

    auto size_bytes = std::as_bytes(std::span(size_buffer));
    const auto size = consume_and_decode_object<SizePrefix>(size_bytes);

    auto task_buffer = EncodedBytes(size, '\0');
    const auto task_buffer_stream_size
        = static_cast<std::streamsize>(task_buffer.size());
    if (!in.read(task_buffer.data(), task_buffer_stream_size)) {
        std::abort();
    }

    const EncodedBytesView task_bytes = std::as_bytes(std::span(task_buffer));
    auto task = decode_task_bytes(task_bytes);
    return task;
}

} // namespace worker_protocol