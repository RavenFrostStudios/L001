// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "edit.hpp"
#include "source.hpp"

#include <algorithm>
#include <charconv>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <fstream>
#include <map>
#include <vector>

namespace l001 {
namespace {

class RequestParser {
public:
    explicit RequestParser(std::string_view input) : input_(input) {}

    EditRequest parse() {
        EditRequest request;
        bool version = false, document = false, hash = false, symbol = false, replacement = false;
        spaces(); expect('{'); spaces();
        std::map<std::string, bool> seen;
        if (peek() != '}') {
            while (true) {
                std::string key = string();
                if (!seen.emplace(key, true).second) fail("duplicate field '" + key + "'");
                spaces(); expect(':'); spaces();
                if (key == "schema_version") {
                    if (peek() != '1') fail("schema_version must be 1");
                    ++offset_;
                    if (peek() >= '0' && peek() <= '9') fail("schema_version must be 1");
                    version = true;
                } else if (key == "document") { request.document = string(); document = true; }
                else if (key == "expected_hash") { request.expected_hash = string(); hash = true; }
                else if (key == "symbol") { request.symbol = string(); symbol = true; }
                else if (key == "replacement") { request.replacement = string(); replacement = true; }
                else if (key == "apply") {
                    if (input_.substr(offset_, 4) == "true") { request.apply = true; offset_ += 4; }
                    else if (input_.substr(offset_, 5) == "false") { offset_ += 5; }
                    else fail("apply must be boolean");
                } else fail("unknown field '" + key + "'");
                spaces();
                if (peek() == '}') break;
                expect(','); spaces();
            }
        }
        expect('}'); spaces();
        if (offset_ != input_.size()) fail("trailing data");
        if (!version || !document || !hash || !symbol || !replacement)
            fail("missing required field");
        if (request.document.empty() || request.symbol.empty() || request.replacement.empty())
            fail("document, symbol, and replacement must be nonempty");
        bool segment_start = true, qualified = false;
        for (unsigned char c : request.symbol) {
            if (c == '.') {
                if (segment_start) fail("symbol has an empty qualifier");
                segment_start = true;
                qualified = true;
            } else if (segment_start) {
                if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'))
                    fail("symbol must use qualified identifier segments");
                segment_start = false;
            } else if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                         (c >= '0' && c <= '9') || c == '_'))
                fail("symbol must use qualified identifier segments");
        }
        if (!qualified || segment_start) fail("symbol must be qualified");
        if (request.expected_hash.size() != 16 ||
            request.expected_hash.find_first_not_of("0123456789abcdef") != std::string::npos)
            fail("expected_hash must be 16 lowercase hexadecimal digits");
        if (request.replacement.size() > 512 * 1024) fail("replacement exceeds 512 KiB");
        if (request.document.find('\0') != std::string::npos) fail("document contains NUL");
        return request;
    }

private:
    std::string_view input_;
    size_t offset_ = 0;
    char peek() const { return offset_ < input_.size() ? input_[offset_] : '\0'; }
    [[noreturn]] void fail(std::string message) const {
        throw EditError("L001-EDIT-001", "invalid edit request at byte " +
                        std::to_string(offset_) + ": " + message);
    }
    void spaces() {
        while (peek() == ' ' || peek() == '\n' || peek() == '\r' || peek() == '\t') ++offset_;
    }
    void expect(char wanted) {
        if (peek() != wanted) fail(std::string("expected '") + wanted + "'");
        ++offset_;
    }
    static void utf8(std::string& output, uint32_t value) {
        if (value <= 0x7f) output += static_cast<char>(value);
        else if (value <= 0x7ff) {
            output += static_cast<char>(0xc0 | (value >> 6));
            output += static_cast<char>(0x80 | (value & 0x3f));
        } else if (value <= 0xffff) {
            output += static_cast<char>(0xe0 | (value >> 12));
            output += static_cast<char>(0x80 | ((value >> 6) & 0x3f));
            output += static_cast<char>(0x80 | (value & 0x3f));
        } else {
            output += static_cast<char>(0xf0 | (value >> 18));
            output += static_cast<char>(0x80 | ((value >> 12) & 0x3f));
            output += static_cast<char>(0x80 | ((value >> 6) & 0x3f));
            output += static_cast<char>(0x80 | (value & 0x3f));
        }
    }
    uint32_t hex4() {
        if (offset_ + 4 > input_.size()) fail("short Unicode escape");
        uint32_t value = 0;
        for (size_t i = 0; i < 4; ++i) {
            char c = input_[offset_++];
            value <<= 4;
            if (c >= '0' && c <= '9') value += c - '0';
            else if (c >= 'a' && c <= 'f') value += c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') value += c - 'A' + 10;
            else fail("invalid Unicode escape");
        }
        return value;
    }
    std::string string() {
        expect('"');
        std::string output;
        while (peek() != '"') {
            if (offset_ >= input_.size()) fail("unterminated string");
            unsigned char c = static_cast<unsigned char>(input_[offset_++]);
            if (c < 0x20) fail("control character in string");
            if (c != '\\') { output += static_cast<char>(c); continue; }
            if (offset_ >= input_.size()) fail("unfinished escape");
            switch (char escape = input_[offset_++]) {
            case '"': case '\\': case '/': output += escape; break;
            case 'b': output += '\b'; break;
            case 'f': output += '\f'; break;
            case 'n': output += '\n'; break;
            case 'r': output += '\r'; break;
            case 't': output += '\t'; break;
            case 'u': {
                uint32_t value = hex4();
                if (value >= 0xd800 && value <= 0xdbff) {
                    if (input_.substr(offset_, 2) != "\\u") fail("missing low surrogate");
                    offset_ += 2;
                    uint32_t low = hex4();
                    if (low < 0xdc00 || low > 0xdfff) fail("invalid low surrogate");
                    value = 0x10000 + ((value - 0xd800) << 10) + (low - 0xdc00);
                } else if (value >= 0xdc00 && value <= 0xdfff) fail("unpaired low surrogate");
                utf8(output, value);
                break;
            }
            default: fail("unknown escape");
            }
        }
        ++offset_;
        return output;
    }
};

std::string read_bytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw EditError("L001-EDIT-004", "checked source disappeared: " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

#ifndef _WIN32
void write_all(int fd, std::string_view bytes) {
    while (!bytes.empty()) {
        ssize_t count = ::write(fd, bytes.data(), bytes.size());
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw EditError("L001-EDIT-005", "cannot write replacement file");
        bytes.remove_prefix(static_cast<size_t>(count));
    }
}
#endif

} // namespace

EditRequest parse_edit_request(std::string_view json) {
    if (json.size() > 1024 * 1024)
        throw EditError("L001-EDIT-001", "edit request exceeds 1 MiB");
    try { SourceSnapshot valid(std::string(json), "<edit request>"); }
    catch (const Diagnostic&) { throw EditError("L001-EDIT-001", "edit request is not valid UTF-8"); }
    return RequestParser(json).parse();
}

void atomic_compare_replace(const std::filesystem::path& target, std::string_view expected,
                            std::string_view replacement,
                            const std::map<std::filesystem::path, std::string>& checked_sources,
                            const std::function<void()>& before_compare) {
#ifdef _WIN32
    auto checked_target = checked_sources.find(target);
    if (checked_target == checked_sources.end() || checked_target->second != expected)
        throw EditError("L001-EDIT-005", "target snapshot is not in checked sources");
    HANDLE original = CreateFileW(target.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (original == INVALID_HANDLE_VALUE)
        throw EditError("L001-EDIT-004", "target changed or cannot be opened");
    std::filesystem::path temporary;
    HANDLE temporary_handle = INVALID_HANDLE_VALUE;
    try {
        BY_HANDLE_FILE_INFORMATION original_info{};
        if (!GetFileInformationByHandle(original, &original_info) ||
            (original_info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            throw EditError("L001-EDIT-004", "target is not a regular file");
        if (before_compare) before_compare();
        for (const auto& [path, bytes] : checked_sources)
            if (read_bytes(path) != bytes)
                throw EditError("L001-EDIT-004", "checked source changed concurrently: " + path.string());
        if (read_bytes(target) != expected)
            throw EditError("L001-EDIT-004", "target changed concurrently");
        for (unsigned attempt = 0; attempt < 32; ++attempt) {
            auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            temporary = target.wstring() + L".edit-" + std::to_wstring(_getpid()) +
                L"-" + std::to_wstring(stamp) + L"-" + std::to_wstring(attempt);
            temporary_handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                                           CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (temporary_handle != INVALID_HANDLE_VALUE) break;
            if (GetLastError() != ERROR_FILE_EXISTS)
                throw EditError("L001-EDIT-005", "cannot create replacement file");
        }
        if (temporary_handle == INVALID_HANDLE_VALUE)
            throw EditError("L001-EDIT-005", "cannot create replacement file");
        auto remaining = replacement;
        while (!remaining.empty()) {
            DWORD chunk = static_cast<DWORD>(std::min<size_t>(remaining.size(), 1024 * 1024));
            DWORD written = 0;
            if (!WriteFile(temporary_handle, remaining.data(), chunk, &written, nullptr) || !written)
                throw EditError("L001-EDIT-005", "cannot write replacement file");
            remaining.remove_prefix(written);
        }
        if (!FlushFileBuffers(temporary_handle))
            throw EditError("L001-EDIT-005", "cannot sync replacement file");
        CloseHandle(temporary_handle); temporary_handle = INVALID_HANDLE_VALUE;
        for (const auto& [path, bytes] : checked_sources)
            if (read_bytes(path) != bytes)
                throw EditError("L001-EDIT-004", "checked source changed concurrently: " + path.string());
        BY_HANDLE_FILE_INFORMATION current_info{};
        HANDLE current = CreateFileW(target.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (current == INVALID_HANDLE_VALUE)
            throw EditError("L001-EDIT-004", "target changed before replacement");
        bool same_file = GetFileInformationByHandle(current, &current_info) &&
            current_info.dwVolumeSerialNumber == original_info.dwVolumeSerialNumber &&
            current_info.nFileIndexHigh == original_info.nFileIndexHigh &&
            current_info.nFileIndexLow == original_info.nFileIndexLow &&
            !(current_info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
        CloseHandle(current);
        if (!same_file || read_bytes(target) != expected)
            throw EditError("L001-EDIT-004", "target changed before replacement");
        CloseHandle(original); original = INVALID_HANDLE_VALUE;
        if (!ReplaceFileW(target.c_str(), temporary.c_str(), nullptr,
                          REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr))
            throw EditError("L001-EDIT-005", "cannot atomically replace target (Windows error " +
                            std::to_string(GetLastError()) + ")");
        temporary.clear();
    } catch (...) {
        if (temporary_handle != INVALID_HANDLE_VALUE) CloseHandle(temporary_handle);
        if (!temporary.empty()) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
        }
        if (original != INVALID_HANDLE_VALUE) CloseHandle(original);
        throw;
    }
#else
    auto checked_target = checked_sources.find(target);
    if (checked_target == checked_sources.end() || checked_target->second != expected)
        throw EditError("L001-EDIT-005", "target snapshot is not in checked sources");
    int source_fd = ::open(target.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (source_fd < 0) throw EditError("L001-EDIT-004", "target changed or cannot be opened");
    std::string temporary;
    int temporary_fd = -1;
    try {
        if (::flock(source_fd, LOCK_EX) != 0)
            throw EditError("L001-EDIT-005", "cannot lock target");
        struct stat original{};
        if (::fstat(source_fd, &original) != 0 || !S_ISREG(original.st_mode))
            throw EditError("L001-EDIT-004", "target is not a regular file");
        if (before_compare) before_compare();
        for (const auto& [path, bytes] : checked_sources)
            if (read_bytes(path) != bytes)
                throw EditError("L001-EDIT-004", "checked source changed concurrently: " + path.string());
        if (read_bytes(target) != expected)
            throw EditError("L001-EDIT-004", "target changed concurrently");
        temporary = target.string() + ".edit-XXXXXX";
        std::vector<char> pattern(temporary.begin(), temporary.end());
        pattern.push_back('\0');
        temporary_fd = ::mkstemp(pattern.data());
        if (temporary_fd < 0) throw EditError("L001-EDIT-005", "cannot create replacement file");
        temporary = pattern.data();
        if (::fchmod(temporary_fd, original.st_mode & 0777) != 0)
            throw EditError("L001-EDIT-005", "cannot set replacement permissions");
        write_all(temporary_fd, replacement);
        if (::fsync(temporary_fd) != 0)
            throw EditError("L001-EDIT-005", "cannot sync replacement file");
        struct stat current{};
        if (::lstat(target.c_str(), &current) != 0 || current.st_dev != original.st_dev ||
            current.st_ino != original.st_ino || read_bytes(target) != expected)
            throw EditError("L001-EDIT-004", "target changed before replacement");
        if (::rename(temporary.c_str(), target.c_str()) != 0)
            throw EditError("L001-EDIT-005", "cannot atomically replace target");
        temporary.clear();
        ::close(temporary_fd); temporary_fd = -1;
        int directory = ::open(target.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (directory >= 0) { ::fsync(directory); ::close(directory); }
        ::close(source_fd);
    } catch (...) {
        if (temporary_fd >= 0) ::close(temporary_fd);
        if (!temporary.empty()) ::unlink(temporary.c_str());
        ::close(source_fd);
        throw;
    }
#endif
}

} // namespace l001
