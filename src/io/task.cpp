#include "include/task.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <span>
#include <string>

using ObjectBytesView = std::span<const std::byte>;
using SizePrefix = std::size_t;

static void append_bytes(EncodedBytes &out, ObjectBytesView bytes) {
    out.append(reinterpret_cast<const char *>(bytes.data()), bytes.size());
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
    for_each_task_field(task, [&](const auto &field) {
        encode_and_append_field(result, field);
    });
    return result;
}
PageTask decode_task(EncodedBytesView encoded) {
    auto result = PageTask{};
    for_each_task_field(result, [&](auto &field) {
        consume_and_decode_field(encoded, field);
    });
    if (!encoded.empty()) {
        std::abort();
    }
    return result;
}