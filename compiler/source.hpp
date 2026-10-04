// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace l001 {

struct Span {
    size_t start = 0;
    size_t end = 0;
};

struct Diagnostic : std::runtime_error {
    Span span;
    Diagnostic(Span at, std::string message);
};

struct LineColumn {
    size_t line;
    size_t column;
};

class SourceSnapshot {
public:
    static constexpr size_t max_bytes = 8 * 1024 * 1024;

    explicit SourceSnapshot(std::string bytes, std::string path = {});

    const std::string& bytes() const { return bytes_; }
    const std::string& path() const { return path_; }
    const std::vector<size_t>& line_starts() const { return line_starts_; }
    LineColumn line_column(size_t byte_offset) const;

private:
    const std::string bytes_;
    const std::string path_;
    const std::vector<size_t> line_starts_;
};

} // namespace l001
