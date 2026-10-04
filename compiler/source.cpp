// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "source.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

namespace l001 {

Diagnostic::Diagnostic(Span at, std::string message)
    : std::runtime_error(std::move(message)), span(at) {}

namespace {

bool continuation(unsigned char byte) { return (byte & 0xc0) == 0x80; }

void validate_utf8(std::string_view bytes) {
    for (size_t i = 0; i < bytes.size();) {
        auto first = static_cast<unsigned char>(bytes[i]);
        if (first < 0x80) { ++i; continue; }
        if (first == 0xc0 || first == 0xc1) {
            if (i + 1 < bytes.size() && continuation(static_cast<unsigned char>(bytes[i + 1])))
                throw Diagnostic({i, i + 2}, "overlong UTF-8 sequence");
            throw Diagnostic({i, i + 1}, "invalid UTF-8 leading byte");
        }
        size_t width = first >= 0xc2 && first <= 0xdf ? 2
                     : first >= 0xe0 && first <= 0xef ? 3
                     : first >= 0xf0 && first <= 0xf4 ? 4 : 0;
        if (width == 0) throw Diagnostic({i, i + 1}, "invalid UTF-8 leading byte");
        for (size_t offset = 1; offset < width; ++offset) {
            if (i + offset >= bytes.size())
                throw Diagnostic({i, bytes.size()}, "truncated UTF-8 sequence");
            if (!continuation(static_cast<unsigned char>(bytes[i + offset])))
                throw Diagnostic({i + offset, i + offset + 1}, "invalid UTF-8 continuation byte");
        }
        auto second = static_cast<unsigned char>(bytes[i + 1]);
        if ((first == 0xe0 && second < 0xa0) ||
            (first == 0xed && second > 0x9f) ||
            (first == 0xf0 && second < 0x90) ||
            (first == 0xf4 && second > 0x8f))
            throw Diagnostic({i, i + width}, "invalid UTF-8 scalar sequence");
        i += width;
    }
}

std::vector<size_t> build_line_starts(std::string_view bytes) {
    if (bytes.size() > SourceSnapshot::max_bytes)
        throw Diagnostic({SourceSnapshot::max_bytes, SourceSnapshot::max_bytes + 1},
                         "source exceeds 8 MiB limit");
    std::vector<size_t> starts{0};
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (bytes[i] == '\n') starts.push_back(i + 1);
    }
    return starts;
}

} // namespace

SourceSnapshot::SourceSnapshot(std::string bytes, std::string path)
    : bytes_(std::move(bytes)), path_(std::move(path)), line_starts_(build_line_starts(bytes_)) {
    validate_utf8(bytes_);
}

LineColumn SourceSnapshot::line_column(size_t byte_offset) const {
    if (byte_offset > bytes_.size()) throw std::out_of_range("source byte offset is out of range");
    auto it = std::upper_bound(line_starts_.begin(), line_starts_.end(), byte_offset);
    size_t index = static_cast<size_t>(it - line_starts_.begin() - 1);
    return {index + 1, byte_offset - line_starts_[index] + 1};
}

} // namespace l001
