// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "builtins.hpp"
#include "capabilities.hpp"
#include "checker.hpp"
#include "lexer.hpp"
#include "formatter.hpp"
#include "edit.hpp"
#include "inspect.hpp"
#include "invalidation.hpp"
#include "manifest.hpp"
#include "metadata.hpp"
#include "mir.hpp"
#include "modules.hpp"
#include "parser.hpp"
#include "scalar.hpp"
#include "semantic.hpp"
#include "source.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <thread>
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <utility>
#include <vector>

namespace {

using l001::Span;
bool json_diagnostics = false;
bool edit_response_emitted = false;
std::string emitted_c_json;
std::string emitted_metadata_json;
std::string emitted_hir_json;
std::string emitted_mir_json;
std::string emitted_inspection_json;
std::string emitted_invalidation_json;
bool has_program_streams = false;
std::string program_stdout_base64;
std::string program_stderr_base64;
bool program_stdout_truncated = false;
bool program_stderr_truncated = false;
struct DiagnosticRecord {
    std::string code;
    std::string category;
    std::string message;
    std::string file;
    std::optional<Span> span;
    size_t line = 0, column = 0, end_line = 0, end_column = 0;
    std::vector<std::string> related;
    std::vector<std::string> suggestions;
};
std::vector<DiagnosticRecord> diagnostic_records;

using l001::Diagnostic;
using l001::SourceSnapshot;
using l001::Span;
using l001::Token;
using l001::TokenKind;
using l001::SemanticModel;
using l001::SymbolId;

int source_line(const std::string& source, Span span) {
    return 1 + static_cast<int>(std::count(source.begin(), source.begin() + std::min(span.start, source.size()), '\n'));
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw l001::ManifestError("cannot read '" + path.string() + "'");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void write_file(const std::filesystem::path& path, const std::string& data) {
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot write '" + path.string() + "'");
    file << data;
    if (!file) throw std::runtime_error("failed while writing '" + path.string() + "'");
}
int process_id() {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}
volatile std::sig_atomic_t cancelled = 0;
void cancel_handler(int) { cancelled = 1; }

struct ProcessResult {
    int status = 0;
    bool timed_out = false;
    bool was_cancelled = false;
    bool stdout_truncated = false;
    bool stderr_truncated = false;
    std::string stdout_text;
    std::string stderr_text;
};

void append_bounded(std::string& target, bool& truncated, const char* data, size_t size,
                    size_t limit) {
    size_t available = target.size() < limit ? limit - target.size() : 0;
    target.append(data, std::min(size, available));
    if (size > available) truncated = true;
}

ProcessResult process(const std::vector<std::string>& arguments, int timeout_ms = 120000,
                      size_t output_limit = 1024 * 1024) {
    if (arguments.empty()) throw std::logic_error("empty subprocess argv");
#ifdef _WIN32
    auto wide = [](const std::string& value) {
        if (value.empty()) return std::wstring{};
        int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                        static_cast<int>(value.size()), nullptr, 0);
        if (count <= 0) throw std::runtime_error("subprocess argument is not UTF-8");
        std::wstring result(static_cast<size_t>(count), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                            static_cast<int>(value.size()), result.data(), count);
        return result;
    };
    auto quote = [](const std::wstring& value) {
        if (!value.empty() && value.find_first_of(L" \t\n\v\"") == std::wstring::npos)
            return value;
        std::wstring result = L"\"";
        size_t slashes = 0;
        for (wchar_t character : value) {
            if (character == L'\\') { ++slashes; continue; }
            if (character == L'"') {
                result.append(slashes * 2 + 1, L'\\');
                result += L'"';
            } else {
                result.append(slashes, L'\\');
                result += character;
            }
            slashes = 0;
        }
        result.append(slashes * 2, L'\\');
        result += L'"';
        return result;
    };
    std::wstring command;
    for (const auto& argument : arguments) {
        if (!command.empty()) command += L' ';
        command += quote(wide(argument));
    }
    struct Handle {
        HANDLE value = nullptr;
        ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    } out_read, out_write, err_read, err_write, job, child_handle, thread_handle;
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    if (!CreatePipe(&out_read.value, &out_write.value, &security, 0) ||
        !CreatePipe(&err_read.value, &err_write.value, &security, 0) ||
        !SetHandleInformation(out_read.value, HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(err_read.value, HANDLE_FLAG_INHERIT, 0))
        throw std::runtime_error("cannot create subprocess pipes");
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = out_write.value;
    startup.hStdError = err_write.value;
    PROCESS_INFORMATION child{};
    ProcessResult result;
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &child)) {
        result.status = 127;
        result.stderr_text = "l001c: tool unavailable: " + arguments[0] +
            ": Windows error " + std::to_string(GetLastError()) + "\n";
        return result;
    }
    child_handle.value = child.hProcess;
    thread_handle.value = child.hThread;
    job.value = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation,
                                                &limits, sizeof(limits)) ||
        !AssignProcessToJobObject(job.value, child_handle.value)) {
        TerminateProcess(child_handle.value, 126);
        throw std::runtime_error("cannot contain subprocess job");
    }
    if (ResumeThread(thread_handle.value) == static_cast<DWORD>(-1)) {
        TerminateJobObject(job.value, 126);
        throw std::runtime_error("cannot start subprocess");
    }
    CloseHandle(out_write.value); out_write.value = nullptr;
    CloseHandle(err_write.value); err_write.value = nullptr;
    auto drain = [&](HANDLE pipe, std::string& target, bool& truncated) {
        char buffer[4096];
        DWORD size = 0;
        while (ReadFile(pipe, buffer, sizeof(buffer), &size, nullptr) && size)
            append_bounded(target, truncated, buffer, size, output_limit);
    };
    std::thread stdout_reader(drain, out_read.value, std::ref(result.stdout_text),
                              std::ref(result.stdout_truncated));
    std::thread stderr_reader(drain, err_read.value, std::ref(result.stderr_text),
                              std::ref(result.stderr_truncated));
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (true) {
        DWORD wait = WaitForSingleObject(child_handle.value, 50);
        if (wait == WAIT_OBJECT_0) break;
        if (wait == WAIT_FAILED) {
            TerminateJobObject(job.value, 126);
            result.status = 126;
            break;
        }
        if (cancelled || std::chrono::steady_clock::now() >= deadline) {
            result.was_cancelled = cancelled != 0;
            result.timed_out = !result.was_cancelled;
            TerminateJobObject(job.value, result.was_cancelled ? 130 : 124);
            WaitForSingleObject(child_handle.value, INFINITE);
            break;
        }
    }
    DWORD exit_code = 0;
    if (!result.was_cancelled && !result.timed_out && result.status == 0 &&
        !GetExitCodeProcess(child_handle.value, &exit_code)) result.status = 126;
    else if (!result.was_cancelled && !result.timed_out && result.status == 0)
        result.status = static_cast<int>(exit_code);
    else if (result.was_cancelled) result.status = 130;
    else if (result.timed_out) result.status = 124;
    CloseHandle(job.value); job.value = nullptr;
    stdout_reader.join();
    stderr_reader.join();
    return result;
#else
    std::array<int, 2> out{-1, -1}, err{-1, -1};
    if (pipe(out.data()) != 0) throw std::runtime_error("cannot create subprocess stdout pipe");
    if (pipe(err.data()) != 0) {
        close(out[0]); close(out[1]);
        throw std::runtime_error("cannot create subprocess stderr pipe");
    }
    pid_t child = fork();
    if (child < 0) {
        close(out[0]); close(out[1]); close(err[0]); close(err[1]);
        throw std::runtime_error("cannot start subprocess");
    }
    if (child == 0) {
        setpgid(0, 0);
        std::signal(SIGINT, SIG_DFL);
        std::signal(SIGTERM, SIG_DFL);
        close(out[0]); close(err[0]);
        dup2(out[1], STDOUT_FILENO); dup2(err[1], STDERR_FILENO);
        close(out[1]); close(err[1]);
        std::vector<char*> argv;
        for (const auto& arg : arguments) argv.push_back(const_cast<char*>(arg.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        dprintf(STDERR_FILENO, "l001c: tool unavailable: %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    setpgid(child, child);
    close(out[1]); close(err[1]);
    fcntl(out[0], F_SETFL, fcntl(out[0], F_GETFL) | O_NONBLOCK);
    fcntl(err[0], F_SETFL, fcntl(err[0], F_GETFL) | O_NONBLOCK);
    ProcessResult result;
    int raw_status = 0;
    bool exited = false;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    auto drain_deadline = deadline;
    bool sent_kill = false;
    while (!exited || out[0] >= 0 || err[0] >= 0) {
        if (!exited) {
            pid_t waited = waitpid(child, &raw_status, WNOHANG);
            if (waited == child) exited = true;
            else if (waited < 0 && errno != EINTR) {
                kill(-child, SIGKILL); close(out[0]); close(err[0]);
                throw std::runtime_error("subprocess wait failed");
            }
        }
        if (!sent_kill && (cancelled || std::chrono::steady_clock::now() >= deadline)) {
            result.was_cancelled = cancelled != 0;
            result.timed_out = !result.was_cancelled;
            kill(-child, SIGKILL);
            sent_kill = true;
            drain_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        }
        if (sent_kill && std::chrono::steady_clock::now() >= drain_deadline) {
            if (out[0] >= 0) { close(out[0]); out[0] = -1; }
            if (err[0] >= 0) { close(err[0]); err[0] = -1; }
        }
        std::array<pollfd, 2> fds{{{out[0], POLLIN, 0}, {err[0], POLLIN, 0}}};
        int ready = poll(fds.data(), fds.size(), 50);
        if (ready < 0 && errno != EINTR) {
            kill(-child, SIGKILL); close(out[0]); close(err[0]);
            while (waitpid(child, &raw_status, 0) < 0 && errno == EINTR) {}
            throw std::runtime_error("subprocess poll failed");
        }
        for (size_t i = 0; i < fds.size(); ++i) {
            int& fd = i == 0 ? out[0] : err[0];
            if (fd < 0 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            char buffer[4096];
            while (true) {
                ssize_t size = read(fd, buffer, sizeof(buffer));
                if (size > 0) {
                    if (i == 0) append_bounded(result.stdout_text, result.stdout_truncated,
                                               buffer, static_cast<size_t>(size), output_limit);
                    else append_bounded(result.stderr_text, result.stderr_truncated,
                                        buffer, static_cast<size_t>(size), output_limit);
                } else if (size == 0) { close(fd); fd = -1; break; }
                else if (errno == EAGAIN || errno == EINTR) break;
                else { close(fd); fd = -1; break; }
            }
        }
    }
    if (!exited) while (waitpid(child, &raw_status, 0) < 0 && errno == EINTR) {}
    result.status = result.was_cancelled ? 130 : result.timed_out ? 124 :
        WIFEXITED(raw_status) ? WEXITSTATUS(raw_status) :
        WIFSIGNALED(raw_status) ? 128 + WTERMSIG(raw_status) : 4;
    return result;
#endif
}

void forward_process_output(const ProcessResult& result, bool log_only = false) {
    (json_diagnostics || log_only ? std::cerr : std::cout) << result.stdout_text;
    std::cerr << result.stderr_text;
    if (result.stdout_truncated) std::cerr << "l001c: child stdout truncated\n";
    if (result.stderr_truncated) std::cerr << "l001c: child stderr truncated\n";
}

std::string json_string(std::string_view value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result = "\"";
    for (size_t i = 0; i < value.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(value[i]);
        if (c == '"' || c == '\\') { result += '\\'; result += static_cast<char>(c); }
        else if (c < 0x20) {
            result += "\\u00"; result += digits[c >> 4]; result += digits[c & 15];
        } else if (c < 0x80) result += static_cast<char>(c);
        else {
            size_t width = c >= 0xc2 && c <= 0xdf ? 2 :
                           c >= 0xe0 && c <= 0xef ? 3 :
                           c >= 0xf0 && c <= 0xf4 ? 4 : 0;
            bool valid = width && i + width <= value.size();
            for (size_t j = 1; valid && j < width; ++j)
                valid = (static_cast<unsigned char>(value[i + j]) & 0xc0) == 0x80;
            if (valid && width >= 3) {
                unsigned char second = static_cast<unsigned char>(value[i + 1]);
                valid = !((c == 0xe0 && second < 0xa0) || (c == 0xed && second > 0x9f) ||
                          (c == 0xf0 && second < 0x90) || (c == 0xf4 && second > 0x8f));
            }
            if (valid) { result.append(value.substr(i, width)); i += width - 1; }
            else { result += "\\u00"; result += digits[c >> 4]; result += digits[c & 15]; }
        }
    }
    return result + '"';
}

std::string base64_encode(std::string_view bytes) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        uint32_t chunk = static_cast<unsigned char>(bytes[i]) << 16;
        if (i + 1 < bytes.size()) chunk |= static_cast<unsigned char>(bytes[i + 1]) << 8;
        if (i + 2 < bytes.size()) chunk |= static_cast<unsigned char>(bytes[i + 2]);
        result += alphabet[(chunk >> 18) & 63];
        result += alphabet[(chunk >> 12) & 63];
        result += i + 1 < bytes.size() ? alphabet[(chunk >> 6) & 63] : '=';
        result += i + 2 < bytes.size() ? alphabet[chunk & 63] : '=';
    }
    return result;
}

std::string json_array(const std::vector<std::string>& values);

std::pair<std::string, std::string> coded_message(std::string_view message,
                                                   std::string_view fallback) {
    if (message.starts_with("L001-")) {
        size_t colon = message.find(':');
        if (colon != std::string_view::npos && colon < 64) {
            std::string code(message.substr(0, colon));
            if (std::all_of(code.begin(), code.end(), [](unsigned char c) {
                return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
            })) {
                size_t begin = colon + 1;
                while (begin < message.size() && message[begin] == ' ') ++begin;
                return {code, std::string(message.substr(begin))};
            }
        }
    }
    return {std::string(fallback), std::string(message)};
}

std::pair<size_t, size_t> byte_position(std::string_view source, size_t offset) {
    size_t line = 1, column = 1;
    for (size_t i = 0; i < std::min(offset, source.size()); ++i) {
        if (source[i] == '\n') { ++line; column = 1; }
        else ++column;
    }
    return {line, column};
}

void add_record(std::string category, std::string_view raw_message,
                std::string_view fallback, std::string file = {},
                std::optional<Span> span = {}, std::string_view source = {},
                std::vector<std::string> related = {}) {
    if (!json_diagnostics) return;
    auto [code, message] = coded_message(raw_message, fallback);
    DiagnosticRecord record{std::move(code), std::move(category), std::move(message),
                            std::move(file), span, 0, 0, 0, 0, std::move(related), {}};
    if (span) {
        record.span = Span{std::min(span->start, source.size()), std::min(span->end, source.size())};
        if (record.span->end < record.span->start) record.span->end = record.span->start;
        auto [line, column] = byte_position(source, record.span->start);
        auto [end_line, end_column] = byte_position(source, record.span->end);
        record.line = line; record.column = column;
        record.end_line = end_line; record.end_column = end_column;
    }
    if (record.category == "source") {
        if (record.code.starts_with("L001-EFFECT-"))
            record.suggestions.push_back("Declare the required effect on this function and its callers.");
        else if (record.message.find("unknown name") != std::string::npos ||
                 record.code.starts_with("L001-MOD-"))
            record.suggestions.push_back("Check the name, module path, and required import.");
        else if (record.code.starts_with("L001-SYN-"))
            record.suggestions.push_back("Review syntax at the reported byte span.");
    } else if (record.category == "configuration") {
        record.suggestions.push_back("Check command options and local manifest paths.");
    } else if (record.category == "toolchain") {
        record.suggestions.push_back("Inspect the native toolchain log and retained generated C.");
    }
    diagnostic_records.push_back(std::move(record));
}

void add_source_record(std::string_view raw_message, std::string_view fallback,
                       const std::filesystem::path& input, std::string_view source,
                       Span span, const l001::ModuleBundle* bundle = nullptr) {
    if (!json_diagnostics) return;
    if (fallback == "L001-SRC-001" && !raw_message.starts_with("L001-")) {
        if (raw_message.find("UTF-8") != std::string_view::npos ||
            raw_message.find("source exceeds") != std::string_view::npos)
            fallback = "L001-LEX-001";
        else if (raw_message.find("borrow") != std::string_view::npos ||
                 raw_message.find("move") != std::string_view::npos)
            fallback = "L001-OWN-001";
        else if (raw_message.find("type") != std::string_view::npos ||
                 raw_message.find("literal") != std::string_view::npos ||
                 raw_message.find("conversion") != std::string_view::npos ||
                 raw_message.find("argument") != std::string_view::npos)
            fallback = "L001-TYPE-001";
        else fallback = "L001-CHECK-001";
    }
    if (bundle) {
        if (const auto* origin = bundle->origin_at(span)) {
            const auto& unit = bundle->units.at(origin->module);
            size_t start_delta = std::min(span.start - origin->begin,
                                          origin->original.end - origin->original.start);
            size_t end_delta = std::min(span.end >= origin->begin ? span.end - origin->begin : 0,
                                        origin->original.end - origin->original.start);
            Span original{origin->original.start + start_delta,
                          origin->original.start + std::max(start_delta, end_delta)};
            try { original = bundle->original_span(span); }
            catch (const std::logic_error&) { /* A recovery span can end between linked tokens. */ }
            add_record("source", raw_message, fallback, unit.path.string(),
                       original, unit.source);
            return;
        }
    }
    add_record("source", raw_message, fallback, input.string(), span, source);
}

void print_json_diagnostics(int status) {
    std::cout << "{\"schema_version\":1,\"status\":" << status << ",\"diagnostics\":[";
    for (size_t i = 0; i < diagnostic_records.size(); ++i) {
        if (i) std::cout << ',';
        const auto& record = diagnostic_records[i];
        std::cout << "{\"code\":" << json_string(record.code)
                  << ",\"severity\":\"error\",\"category\":" << json_string(record.category)
                  << ",\"message\":" << json_string(record.message)
                  << ",\"file\":" << (record.file.empty() ? "null" : json_string(record.file))
                  << ",\"span\":";
        if (record.span) {
            std::cout << "{\"start\":" << record.span->start << ",\"end\":" << record.span->end
                      << ",\"line\":" << record.line << ",\"column\":" << record.column
                      << ",\"end_line\":" << record.end_line
                      << ",\"end_column\":" << record.end_column << '}';
        } else std::cout << "null";
        std::cout << ",\"related\":[";
        for (size_t j = 0; j < record.related.size(); ++j) {
            if (j) std::cout << ',';
            std::cout << "{\"message\":" << json_string(record.related[j]) << '}';
        }
        std::cout << "],\"suggestions\":" << json_array(record.suggestions) << '}';
    }
    std::cout << ']';
    if (!emitted_c_json.empty()) std::cout << ",\"generated_c\":" << json_string(emitted_c_json);
    if (!emitted_metadata_json.empty()) std::cout << ",\"symbol_metadata\":" << emitted_metadata_json;
    if (!emitted_hir_json.empty()) std::cout << ",\"generated_hir\":" << json_string(emitted_hir_json);
    if (!emitted_mir_json.empty()) std::cout << ",\"generated_mir\":" << json_string(emitted_mir_json);
    if (!emitted_inspection_json.empty()) std::cout << ",\"inspection\":" << emitted_inspection_json;
    if (!emitted_invalidation_json.empty()) std::cout << ",\"invalidation\":" << emitted_invalidation_json;
    if (has_program_streams)
        std::cout << ",\"program_streams\":{\"stdout_base64\":"
                  << json_string(program_stdout_base64) << ",\"stderr_base64\":"
                  << json_string(program_stderr_base64) << ",\"stdout_truncated\":"
                  << (program_stdout_truncated ? "true" : "false")
                  << ",\"stderr_truncated\":"
                  << (program_stderr_truncated ? "true" : "false") << '}';
    std::cout << "}\n";
}

void write_atomic(const std::filesystem::path& path, const std::string& data) {
    auto partial = std::filesystem::path(path.string() + ".partial-" + std::to_string(process_id()));
    try {
        write_file(partial, data);
        std::filesystem::rename(partial, path);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(partial, ignored);
        throw;
    }
}

std::string json_array(const std::vector<std::string>& values) {
    std::string result = "[";
    for (const auto& value : values) {
        if (result.size() != 1) result += ',';
        result += json_string(value);
    }
    return result + ']';
}

std::filesystem::path manifest_path(const std::filesystem::path& input) {
    if (input.filename() == "l001.toml") return input;
    if (std::filesystem::is_directory(input)) return input / "l001.toml";
    return {};
}

std::string normalized_comment(const l001::Trivia& trivia) {
    std::string text = trivia.text;
    if (!text.empty() && text.back() == '\r') text.pop_back();
    return text;
}

bool same_format_lexemes(const l001::Cst& before, const l001::Cst& after) {
    if (before.lexed.tokens.size() != after.lexed.tokens.size()) return false;
    for (size_t i = 0; i < before.lexed.tokens.size(); ++i) {
        const auto& left = before.lexed.tokens[i];
        const auto& right = after.lexed.tokens[i];
        if (left.kind != right.kind || left.text != right.text) return false;
    }
    std::vector<std::pair<l001::TriviaKind, std::string>> left_comments, right_comments;
    for (const auto& item : before.lexed.trivia)
        if (item.kind != l001::TriviaKind::Whitespace)
            left_comments.emplace_back(item.kind, normalized_comment(item));
    for (const auto& item : after.lexed.trivia)
        if (item.kind != l001::TriviaKind::Whitespace)
            right_comments.emplace_back(item.kind, normalized_comment(item));
    return left_comments == right_comments;
}

int run_formatter(int argc, char** argv) {
    std::filesystem::path input = ".";
    bool input_set = false, check = false;
    for (int i = 2; i < argc; ++i) {
        std::string_view option = argv[i];
        if (option == "--check") check = true;
        else if (!option.empty() && option.front() != '-' && !input_set) {
            input = argv[i]; input_set = true;
        } else {
            if (!json_diagnostics) std::cerr << "l001c: unknown fmt option '" << option << "'\n";
            add_record("configuration", "unknown fmt option '" + std::string(option) + "'", "L001-CLI-001");
            return 2;
        }
    }

    std::vector<std::filesystem::path> paths;
    if (auto manifest = manifest_path(input); !manifest.empty()) {
        auto project = l001::resolve_manifest(manifest);
        for (const auto& entry : std::filesystem::recursive_directory_iterator(project.root / "src")) {
            if (entry.is_regular_file() && !entry.is_symlink() && entry.path().extension() == ".l001")
                paths.push_back(entry.path());
        }
        if (paths.empty()) throw l001::ManifestError("fmt project has no .l001 sources under src/");
    } else if (std::filesystem::is_regular_file(input) && input.extension() == ".l001" &&
               !std::filesystem::is_symlink(input)) {
        paths.push_back(input);
    } else {
        throw l001::ManifestError("fmt requires a .l001 source or manifest project");
    }
    std::sort(paths.begin(), paths.end());

    struct Pending { std::filesystem::path path; std::string formatted; };
    std::vector<Pending> pending;
    for (const auto& path : paths) {
        std::string source = read_file(path);
        try {
            SourceSnapshot snapshot(source, path.string());
            auto syntax = l001::parse_cst(l001::lex(snapshot));
            if (!syntax.errors.empty()) {
                const auto& error = syntax.errors.front();
                throw Diagnostic(error.span, error.code + ": " + error.message);
            }
            std::string formatted = l001::format_cst(snapshot, syntax);
            SourceSnapshot formatted_snapshot(formatted, path.string());
            auto reparsed = l001::parse_cst(l001::lex(formatted_snapshot));
            if (!reparsed.errors.empty() || !same_format_lexemes(syntax, reparsed))
                throw std::logic_error("formatter changed syntax tokens or comments");
            if (formatted != source) pending.push_back({path, std::move(formatted)});
        } catch (const Diagnostic& error) {
            add_source_record(error.what(), "L001-SRC-001", path, source, error.span);
            if (!json_diagnostics) {
                auto [line, column] = byte_position(source, error.span.start);
                std::cerr << path << ":" << line << ":" << column << ": error: " << error.what() << "\n";
            }
            return 1;
        }
    }
    if (check) {
        for (const auto& item : pending) {
            if (!json_diagnostics) std::cerr << "would format " << item.path << "\n";
            add_record("source", "file is not canonically formatted", "L001-FMT-001",
                       item.path.string());
        }
        return pending.empty() ? 0 : 1;
    }
    for (const auto& item : pending) {
        write_atomic(item.path, item.formatted);
        if (!json_diagnostics) std::cout << "formatted " << item.path << "\n";
    }
    return 0;
}

int positive_number(std::string_view text, int maximum, const std::string& flag) {
    int value = 0;
    auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
        value < 1 || value > maximum)
        throw l001::ManifestError("invalid " + flag + " value");
    return value;
}

bool is_msvc_compiler(const std::string& cc) {
#ifdef _WIN32
    auto name = std::filesystem::path(cc).filename().string();
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return name == "cl" || name == "cl.exe";
#else
    (void)cc;
    return false;
#endif
}

ProcessResult compiler_version(const std::string& cc, int timeout_ms, size_t output_limit) {
    auto result = process(is_msvc_compiler(cc) ? std::vector<std::string>{cc, "/?"}
                                                 : std::vector<std::string>{cc, "--version"},
                          timeout_ms, output_limit);
    if (is_msvc_compiler(cc) && result.status == 0) {
        auto banner = [](const std::string& stream) -> std::string {
            auto start = stream.find("Microsoft (R) C/C++ Optimizing Compiler Version");
            if (start == std::string::npos) return {};
            return stream.substr(start, stream.find_first_of("\r\n", start) - start);
        };
        auto version = banner(result.stdout_text);
        if (version.empty()) version = banner(result.stderr_text);
        if (version.empty()) {
            result.status = 127;
            result.stderr_text = "l001c: MSVC version banner missing\n";
        } else result.stdout_text = version + "\n";
    }
    return result;
}

int init_project(const std::string& name) {
    if (name.empty() || !std::isalpha(static_cast<unsigned char>(name.front())) ||
        !std::all_of(name.begin() + 1, name.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '_' || c == '-';
        })) throw l001::ManifestError("invalid project name");
    std::filesystem::path root(name);
    if (!std::filesystem::create_directory(root))
        throw l001::ManifestError("project path already exists: '" + root.string() + "'");
    try {
        std::filesystem::create_directory(root / "src");
        write_file(root / "l001.toml", "[project]\nname = " + json_string(name) +
            "\nlanguage = \"0.1\"\nentry = \"src/main.l001\"\n\n"
            "[build]\ntarget = \"host\"\nprofile = \"debug\"\n");
        std::string module = "pkg_";
        static constexpr char digits[] = "0123456789abcdef";
        for (unsigned char c : name) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                module += static_cast<char>(c);
            else { module += '_'; module += digits[c >> 4]; module += digits[c & 15]; }
        }
        write_file(root / "src/main.l001", "module " + module + ";\n\nfn main() -> I32 {\n    return 0;\n}\n");
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
        throw;
    }
    (json_diagnostics ? std::cerr : std::cout) << "created " << root << "\n";
    return 0;
}

int doctor(const std::string& cc, int timeout_ms, size_t output_limit) {
    auto version = compiler_version(cc, timeout_ms, output_limit);
    if (version.status != 0) {
        forward_process_output(version);
        if (version.timed_out) std::cerr << "l001c: toolchain discovery timed out\n";
        if (version.was_cancelled) std::cerr << "l001c: toolchain discovery cancelled\n";
        add_record("toolchain", "toolchain discovery failed", "L001-TOOL-001", {}, {}, {},
                   {"compiler: " + cc});
        return version.was_cancelled ? 130 : 3;
    }
    std::filesystem::path probe;
#ifdef _WIN32
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        probe = std::filesystem::temp_directory_path() /
            ("l001-doctor-" + std::to_string(process_id()) + "-" +
             std::to_string(stamp) + "-" + std::to_string(attempt));
        std::error_code ignored;
        if (std::filesystem::create_directory(probe, ignored)) break;
        if (attempt == 31) throw std::runtime_error("cannot create doctor probe directory");
    }
#else
    std::string probe_template =
        (std::filesystem::temp_directory_path() / "l001-doctor-XXXXXX").string();
    char* created = mkdtemp(probe_template.data());
    if (!created) throw std::runtime_error("cannot create doctor probe directory");
    probe = created;
#endif
    ProcessResult compile;
    try {
        write_file(probe / "probe.c", "int main(void) { return 0; }\n");
        std::vector<std::string> args;
        if (is_msvc_compiler(cc))
            args = {cc, "/nologo", "/std:c17", "/TC", (probe / "probe.c").string(),
                    "/Fo:" + (probe / "probe.obj").string(),
                    "/Fe:" + (probe / "probe.exe").string()};
        else
            args = {cc, "-std=c17", (probe / "probe.c").string(),
                    "-o", (probe / "probe").string()};
        if (!is_msvc_compiler(cc) &&
            std::filesystem::path(cc).filename().string().find("clang") != std::string::npos)
            args.insert(args.begin() + 2, "-fuse-ld=lld");
        compile = process(args, timeout_ms, output_limit);
    } catch (...) {
        std::error_code ignored; std::filesystem::remove_all(probe, ignored); throw;
    }
    std::error_code ignored;
    std::filesystem::remove_all(probe, ignored);
    if (compile.status != 0) {
        forward_process_output(compile);
        if (compile.timed_out) std::cerr << "l001c: SDK probe timed out\n";
        if (compile.was_cancelled) std::cerr << "l001c: SDK probe cancelled\n";
        add_record("toolchain", "C17 SDK probe failed", "L001-TOOL-002", {}, {}, {},
                   {"compiler: " + cc});
        return compile.was_cancelled ? 130 : 3;
    }
    auto line_end = version.stdout_text.find('\n');
    (json_diagnostics ? std::cerr : std::cout) << "host: "
#ifdef _WIN32
              << "Windows"
#else
              << "Linux x86-64 (development target)"
#endif
              << "\ntoolchain: " << version.stdout_text.substr(0, line_end) << "\n"
              << "C17 compile/link: available\n";
    return 0;
}

std::vector<std::filesystem::path> write_module_units(
    const l001::ModuleBundle& bundle, const l001::MirProgram& mir,
    const SourceSnapshot& snapshot, const std::filesystem::path& output,
    bool library_mode = false, std::string* c_header_out = nullptr,
    l001::CEntryMode entry_mode = l001::CEntryMode::Executable) {
    if (library_mode && entry_mode == l001::CEntryMode::Executable)
        entry_mode = l001::CEntryMode::Library;
    auto sections = l001::emit_mir_c_sections(mir, snapshot, true,
        [&](Span span) { return bundle.original_line(span, snapshot); }, library_mode, entry_mode);
    if (c_header_out) *c_header_out = sections.c_header;
    std::filesystem::path directory = output.string() + ".units";
    write_file(directory / "l001_runtime.h",
        "/* Generated by L001, a RavenFrostStudios project. */\n"
        "#ifndef L001_GENERATED_RUNTIME_H\n#define L001_GENERATED_RUNTIME_H\n" +
        sections.runtime_header + "\n#endif\n");
    write_file(directory / "l001_modules.h",
        "/* Generated by L001, a RavenFrostStudios project. */\n"
        "#ifndef L001_GENERATED_MODULES_H\n#define L001_GENERATED_MODULES_H\n"
        "#include \"l001_runtime.h\"\n" + sections.prototypes + "#endif\n");
    std::map<SymbolId, std::string> definitions;
    for (auto& [symbol, definition] : sections.function_definitions)
        definitions.emplace(symbol, std::move(definition));
    std::map<std::string, std::vector<const l001::MirFunction*>> by_module;
    std::string entry_module;
    std::string first_export_module;
    for (const auto& function : mir.functions) {
        if (function.external) continue;
        if (function.is_test && entry_mode != l001::CEntryMode::TestRunner) continue;
        const auto* origin = bundle.origin_at(function.origin.span);
        if (!origin) throw std::logic_error("MIR function has no module source origin");
        by_module[origin->module].push_back(&function);
        if (function.exported_c && first_export_module.empty()) first_export_module = origin->module;
        if (function.name == "main") {
            if (!entry_module.empty()) throw std::logic_error("multiple linked entry functions");
            entry_module = origin->module;
        }
    }
    if (entry_module.empty()) {
        if (entry_mode != l001::CEntryMode::Executable) {
            entry_module = !first_export_module.empty() ? first_export_module :
                (!bundle.units.empty() ? bundle.units.begin()->first : "");
        }
        if (entry_module.empty()) throw std::logic_error("linked entry function is missing");
    }
    for (const auto& [module, unit] : bundle.units) {
        (void)unit;
        by_module[module];
    }
    std::vector<std::filesystem::path> paths;
    size_t ordinal = 0;
    for (const auto& [module, functions] : by_module) {
        std::ostringstream unit;
        unit << "/* Generated by L001, a RavenFrostStudios project. */\n"
             << "/* Generated L001 C17 unit for module " << module << ". */\n"
             << "#include \"l001_modules.h\"\n";
        for (const auto* function : functions) {
            Span original = bundle.original_span(function->origin.span);
            unit << "/* source bytes " << original.start << ":"
                 << original.end << " */\n";
            unit << definitions.at(function->symbol);
        }
        if (module == entry_module) unit << sections.entry_adapter;
        auto path = module == entry_module ? std::filesystem::path(output.string() + ".c") :
            directory / ("l001_unit_" + std::to_string(ordinal) + ".c");
        write_file(path, unit.str());
        paths.push_back(path);
        ++ordinal;
    }
    return paths;
}

struct CheckedEditProgram {
    SourceSnapshot snapshot;
    l001::Cst syntax;
    SemanticModel semantic;
    l001::MirProgram mir;
    std::optional<l001::ModuleBundle> bundle;
};

CheckedEditProgram check_edit_program(
    const std::filesystem::path& entry,
    const std::map<std::filesystem::path, std::string>* overrides = nullptr,
    const l001::ResolvedManifest* manifest = nullptr, bool library = false) {
    auto bundle = l001::load_module_bundle(entry, overrides, manifest);
    std::string bytes;
    if (bundle) bytes = bundle->source;
    else if (overrides) {
        auto found = overrides->find(entry.lexically_normal());
        bytes = found == overrides->end() ? read_file(entry) : found->second;
    } else bytes = read_file(entry);
    SourceSnapshot snapshot(bytes, bundle ? "<linked modules>" : entry.string());
    auto syntax = l001::parse_cst(l001::lex(snapshot));
    if (!syntax.errors.empty()) {
        const auto& error = syntax.errors.front();
        throw Diagnostic(error.span, error.code + ": " + error.message);
    }
    auto semantic = SemanticModel::build(snapshot, syntax);
    semantic.analyze_effects(syntax);
    l001::check_program(syntax, semantic, library);
    auto mir = l001::lower_m0_mir(semantic, snapshot);
    l001::verify_mir(mir);
    return {std::move(snapshot), std::move(syntax), std::move(semantic),
            std::move(mir), std::move(bundle)};
}

std::string clipped_edit_text(std::string_view bytes, bool& clipped) {
    constexpr size_t limit = 4096;
    if (bytes.size() <= limit) return std::string(bytes);
    size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(bytes[end]) & 0xc0) == 0x80) --end;
    clipped = true;
    return std::string(bytes.substr(0, end));
}

int run_edit(int argc, char** argv) {
    std::string document, symbol, expected_hash, actual_hash, result_hash, symbol_id;
    std::string status = "error", code, message, old_text, new_text;
    size_t old_start = 0, old_end = 0;
    bool applied = false, diff_available = false, diff_truncated = false;
    std::vector<std::string> rechecked;
    try {
        if (argc < 3 || argc > 6)
            throw l001::EditError("L001-EDIT-001", "usage: l001c edit REQUEST.json [PROJECT] [--json] [--library]");
        std::filesystem::path request_path;
        std::optional<std::filesystem::path> project_path;
        bool library = false;
        for (int i = 2; i < argc; ++i) {
            std::string_view argument = argv[i];
            if (argument == "--json") continue;
            if (argument == "--library") { library = true; continue; }
            if (argument.starts_with("--"))
                throw l001::EditError("L001-EDIT-001", "unknown edit option '" + std::string(argument) + "'");
            if (request_path.empty()) request_path = argument;
            else if (!project_path) project_path = argument;
            else throw l001::EditError("L001-EDIT-001", "too many edit arguments");
        }
        if (request_path.empty())
            throw l001::EditError("L001-EDIT-001", "edit request path is required");
        request_path = std::filesystem::absolute(request_path).lexically_normal();
        auto request = l001::parse_edit_request(read_file(request_path));
        symbol = request.symbol;
        expected_hash = request.expected_hash;
        std::filesystem::path base = request_path.parent_path();
        std::optional<l001::ResolvedManifest> manifest;
        if (project_path) {
            auto path = manifest_path(*project_path);
            if (path.empty())
                throw l001::EditError("L001-EDIT-007", "project must be a manifest or its directory");
            manifest = l001::resolve_manifest(path);
            base = manifest->root;
        }
        std::filesystem::path target = request.document;
        if (target.is_relative()) target = base / target;
        target = std::filesystem::absolute(target).lexically_normal();
        document = target.string();
        if (target.extension() != ".l001" || std::filesystem::is_symlink(target) ||
            !std::filesystem::is_regular_file(target))
            throw l001::EditError("L001-EDIT-007", "document must be an existing regular .l001 file");
        if (std::filesystem::canonical(target) != target)
            throw l001::EditError("L001-EDIT-007", "document path must not traverse a symlink");
        std::filesystem::path entry = target;
        if (!manifest) {
            if (auto source_root = l001::find_source_root(target)) {
                auto found = source_root->parent_path() / "l001.toml";
                if (std::filesystem::is_regular_file(found)) manifest = l001::resolve_manifest(found);
            }
        }
        if (manifest) {
            auto relative = target.lexically_relative(manifest->root);
            if (relative.empty() || *relative.begin() == std::filesystem::path(".."))
                throw l001::EditError("L001-EDIT-007", "document is outside the project root");
            entry = manifest->entry;
        }
        entry = std::filesystem::absolute(entry).lexically_normal();
        std::string disk_bytes = read_file(target);
        SourceSnapshot disk_snapshot(disk_bytes, document);
        actual_hash = l001::module_hash_hex(SemanticModel::fingerprint(disk_snapshot));
        if (actual_hash != expected_hash)
            throw l001::EditError("L001-EDIT-002", "document hash is stale");
        auto original = check_edit_program(entry, nullptr, manifest ? &*manifest : nullptr, library);
        auto metadata = original.bundle
            ? l001::build_project_metadata(*original.bundle, entry, original.snapshot,
                                           original.syntax, original.semantic)
            : l001::build_symbol_metadata(original.snapshot, original.syntax,
                                          original.semantic, true);
        const l001::MetadataSummary* selected = nullptr;
        auto find = [&](const auto& values) {
            for (const auto& item : values)
                if (item.qualified_name == symbol && std::filesystem::path(item.source_file) == target)
                    selected = &item;
        };
        find(metadata.functions);
        find(metadata.types);
        find(metadata.constants);
        if (!selected)
            throw l001::EditError("L001-EDIT-003", "symbol does not resolve to a declaration in document");
        symbol_id = l001::module_hash_hex(selected->symbol.value);
        std::string original_bytes;
        std::string module_name;
        if (original.bundle) {
            for (const auto& [name, unit] : original.bundle->units)
                if (unit.path == target) { original_bytes = unit.source; module_name = name; break; }
            if (module_name.empty())
                throw l001::EditError("L001-EDIT-003", "document is not in the checked module graph");
        } else {
            original_bytes = original.snapshot.bytes();
            module_name = original.semantic.module_name();
        }
        if (original_bytes != disk_bytes)
            throw l001::EditError("L001-EDIT-004", "document changed during resolution");
        if (selected->source_span.end > original_bytes.size())
            throw std::logic_error("checked declaration span exceeds document");
        old_start = selected->source_span.start;
        old_end = selected->source_span.end;
        std::string replacement_source = "module " + module_name + ";\n" + request.replacement;
        SourceSnapshot replacement_snapshot(replacement_source, "<replacement>");
        auto replacement_syntax = l001::parse_cst(l001::lex(replacement_snapshot));
        if (!replacement_syntax.errors.empty())
            throw l001::EditError("L001-EDIT-006", "replacement syntax: " +
                                  replacement_syntax.errors.front().message);
        std::vector<const l001::CstNode*> declarations;
        size_t module_count = 0;
        for (size_t id : replacement_syntax.nodes[replacement_syntax.root].children) {
            const auto& node = replacement_syntax.nodes[id];
            if (node.kind == l001::CstKind::Module) ++module_count;
            else declarations.push_back(&node);
        }
        auto expected_kind = selected->kind == "record" ? l001::CstKind::Record :
            selected->kind == "enum" ? l001::CstKind::Enum :
            selected->kind == "constant" ? l001::CstKind::Constant :
            selected->kind == "extern_function" ? l001::CstKind::ExternFunction :
            l001::CstKind::Function;
        std::string bare = symbol.substr(symbol.rfind('.') + 1);
        if (module_count != 1 || declarations.size() != 1 ||
            declarations.front()->kind != expected_kind ||
            (declarations.front()->detail.starts_with("pub ") ?
             declarations.front()->detail.substr(4) : declarations.front()->detail) != bare)
            throw l001::EditError("L001-EDIT-003", "replacement must be one declaration with the same symbol and kind");
        std::string staged = original_bytes.substr(0, old_start) + request.replacement +
                             original_bytes.substr(old_end);
        bool old_clipped = false, new_clipped = false;
        old_text = clipped_edit_text(std::string_view(original_bytes).substr(old_start, old_end - old_start),
                                     old_clipped);
        new_text = clipped_edit_text(request.replacement, new_clipped);
        diff_truncated = old_clipped || new_clipped;
        diff_available = true;
        std::map<std::filesystem::path, std::string> overrides{{target, staged}};
        auto checked = check_edit_program(entry, &overrides, manifest ? &*manifest : nullptr, library);
        auto updated_metadata = checked.bundle
            ? l001::build_project_metadata(*checked.bundle, entry, checked.snapshot,
                                           checked.syntax, checked.semantic)
            : l001::build_symbol_metadata(checked.snapshot, checked.syntax,
                                          checked.semantic, true);
        bool same_symbol = false;
        for (const auto& item : updated_metadata.functions)
            if (item.qualified_name == symbol && item.symbol == selected->symbol) same_symbol = true;
        for (const auto& item : updated_metadata.types)
            if (item.qualified_name == symbol && item.symbol == selected->symbol) same_symbol = true;
        for (const auto& item : updated_metadata.constants)
            if (item.qualified_name == symbol && item.symbol == selected->symbol) same_symbol = true;
        if (!same_symbol)
            throw l001::EditError("L001-EDIT-003", "edited symbol identity changed");
        std::map<std::filesystem::path, std::string> checked_sources;
        if (original.bundle) {
            for (const auto& [name, unit] : original.bundle->units) {
                rechecked.push_back(name);
                checked_sources.emplace(unit.path, unit.source);
            }
        } else {
            rechecked.push_back(module_name);
            checked_sources.emplace(target, original_bytes);
        }
        result_hash = l001::module_hash_hex(SemanticModel::fingerprint(SourceSnapshot(staged, document)));
        if (request.apply) {
            l001::atomic_compare_replace(target, original_bytes, staged, checked_sources);
            applied = true;
            status = "applied";
        } else status = "preview";
    } catch (const l001::EditError& error) {
        code = error.code;
        message = error.what();
    } catch (const Diagnostic& error) {
        code = "L001-EDIT-006";
        message = std::string("replacement or dependent check failed at byte ") +
                  std::to_string(error.span.start) + ": " + error.what();
    } catch (const l001::ModuleError& error) {
        code = "L001-EDIT-006";
        message = error.what();
    } catch (const std::exception& error) {
        code = "L001-EDIT-005";
        message = error.what();
    }
    edit_response_emitted = true;
    std::cout << "{\"schema_version\":1,\"status\":" << json_string(status)
              << ",\"document\":" << (document.empty() ? "null" : json_string(document))
              << ",\"symbol\":" << (symbol.empty() ? "null" : json_string(symbol))
              << ",\"symbol_id\":" << (symbol_id.empty() ? "null" : json_string(symbol_id))
              << ",\"expected_hash\":" << (expected_hash.empty() ? "null" : json_string(expected_hash))
              << ",\"actual_hash\":" << (actual_hash.empty() ? "null" : json_string(actual_hash))
              << ",\"result_hash\":" << (result_hash.empty() ? "null" : json_string(result_hash))
              << ",\"applied\":" << (applied ? "true" : "false")
              << ",\"diff\":";
    if (diff_available)
        std::cout << "{\"old_start\":" << old_start << ",\"old_end\":" << old_end
                  << ",\"old_text\":" << json_string(old_text)
                  << ",\"new_text\":" << json_string(new_text)
                  << ",\"truncated\":" << (diff_truncated ? "true" : "false") << '}';
    else std::cout << "null";
    std::cout << ",\"rechecked_modules\":" << json_array(rechecked)
              << ",\"diagnostics\":[";
    if (!code.empty()) std::cout << "{\"code\":" << json_string(code)
                                 << ",\"message\":" << json_string(message)
                                 << ",\"span\":null}";
    std::cout << "],\"error\":";
    if (!code.empty()) std::cout << "{\"code\":" << json_string(code)
                                 << ",\"message\":" << json_string(message)
                                 << ",\"span\":null}";
    else std::cout << "null";
    std::cout << "}\n";
    return code.empty() ? 0 : 1;
}

std::optional<l001::InvalidationState> read_invalidation_state(const std::filesystem::path& path) {
    if (!std::filesystem::is_regular_file(path)) return std::nullopt;
    return l001::parse_invalidation_state(read_file(path));
}

std::string invalidation_report_json(const l001::InvalidationState& current,
                                     const l001::InvalidationResult& change,
                                     bool hit, bool semantic_rechecked) {
    auto names = [](const std::set<std::string>& values) {
        return std::vector<std::string>(values.begin(), values.end());
    };
    std::vector<std::string> rechecked;
    if (semantic_rechecked)
        for (const auto& [name, stamp] : current.modules) {
            (void)stamp;
            rechecked.push_back(name);
        }
    std::ostringstream out;
    out << "{\"schema_version\":1,\"cache_key\":" << json_string(current.key)
        << ",\"context_hash\":" << json_string(current.context_hash)
        << ",\"cache_hit\":" << (hit ? "true" : "false")
        << ",\"context_changed\":" << (change.context_changed ? "true" : "false")
        << ",\"changed_modules\":" << json_array(names(change.changed))
        << ",\"interface_changed_modules\":" << json_array(names(change.interface_changed))
        << ",\"body_changed_modules\":" << json_array(names(change.body_changed))
        << ",\"invalidated_modules\":" << json_array(names(change.invalidated))
        << ",\"rechecked_modules\":" << json_array(rechecked)
        << ",\"proof_status\":\"not_reused\"}";
    return out.str();
}

std::string cache_context_base(const l001::ResolvedManifest& manifest, bool release,
                               std::string_view cc) {
    std::ostringstream out;
    out << "l001-cache-context-v1\ncompiler=0.1.0-m1\nbinary="
        << l001::compiler_binary_hash() << "\nruntime=" << l001::runtime_cache_epoch()
        << "\ntarget=" << manifest.target << "\nprofile="
        << (release ? "release" : "debug") << "\ncc=" << cc
        << "\nmanifest=" << manifest.manifest_hash << '\n';
    for (const auto& dependency : manifest.dependencies)
        out << "dependency " << dependency.name << ' ' << dependency.content_hash << '\n';
    for (const auto& native : manifest.native_sources)
        out << "native-source " << native.path << ' ' << native.hash << '\n';
    for (const auto& include : manifest.native_include_dirs)
        out << "native-include " << include.path << ' ' << include.hash << '\n';
    for (const auto& library : manifest.native_libraries)
        out << "native-library " << library.value << ' ' << library.content_hash << '\n';
    return out.str();
}

std::string capabilities_json() {
    return l001::build_capabilities_json([](std::string_view v) { return json_string(v); });
}

int run(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: l001c <version|capabilities|doctor|init|check|emit|build|run|test|fmt|inspect|edit> ...\n";
        add_record("configuration", "missing command", "L001-CLI-001");
        return 2;
    }
    std::string command = argv[1];
#ifdef L001_TEST_INJECT_INTERNAL
    if (command == "__test_internal") throw std::logic_error("injected internal diagnostic");
#endif
    if (command == "version") {
        (json_diagnostics ? std::cerr : std::cout)
            << "l001c 0.1.0-m1 (language 0.1; schema 1)\n";
        return 0;
    }
    if (command == "capabilities") {
        if (argc != 3 || std::string_view(argv[2]) != "--json") {
            if (!json_diagnostics) std::cerr << "l001c: capabilities requires --json\n";
            add_record("configuration", "capabilities requires --json", "L001-CLI-001");
            return 2;
        }
        std::cout << capabilities_json();
        edit_response_emitted = true;
        return 0;
    }
    if (command == "verify" || command == "eval") {
        std::string message = "reserved command '" + command + "' is not implemented";
        if (!json_diagnostics) std::cerr << "l001c: " << message << "\n";
        add_record("configuration", message, "L001-UNSUPPORTED-001");
        return 2;
    }
    if (command == "init") {
        if (argc != 3) {
            std::cerr << "l001c: init requires one project name\n";
            add_record("configuration", "init requires one project name", "L001-CLI-001");
            return 2;
        }
        return init_project(argv[2]);
    }
    if (command == "fmt") return run_formatter(argc, argv);
    if (command == "edit") return run_edit(argc, argv);
    if (command == "doctor") {
        std::string cc =
#ifdef _WIN32
            "cl";
#else
            "clang";
#endif
        int timeout_ms = 120000;
        std::optional<std::filesystem::path> project;
        for (int i = 2; i < argc; ++i) {
            std::string option = argv[i];
            if (option == "--cc" && i + 1 < argc) cc = argv[++i];
            else if (option == "--timeout-ms" && i + 1 < argc)
                timeout_ms = positive_number(argv[++i], 600000, option);
            else if (!option.empty() && option.front() != '-' && !project) project = option;
            else {
                std::cerr << "l001c: unknown doctor option '" << option << "'\n";
                add_record("configuration", "unknown doctor option '" + option + "'", "L001-CLI-001");
                return 2;
            }
        }
        std::optional<l001::ResolvedManifest> manifest;
        if (project) {
            auto path = manifest_path(*project);
            if (path.empty()) throw l001::ManifestError("doctor requires a project directory or l001.toml");
            manifest = l001::resolve_manifest(path);
        } else if (std::filesystem::is_regular_file("l001.toml")) {
            manifest = l001::resolve_manifest("l001.toml");
        }
        int status = doctor(cc, timeout_ms, 1024 * 1024);
        if (status == 0 && manifest)
            (json_diagnostics ? std::cerr : std::cout)
                << "project: " << manifest->name << "\n"
                << "target: " << manifest->target << "\n"
                << "profile: " << manifest->profile << "\n";
        return status;
    }
    if (command != "check" && command != "emit" && command != "build" &&
        command != "run" && command != "test" && command != "inspect") {
        std::cerr << "l001c: unsupported command '" << command << "'\n";
        add_record("configuration", "unsupported command '" + command + "'", "L001-CLI-001");
        return 2;
    }
    int cursor = 2;
    std::filesystem::path input = ".";
    bool input_set = false;
    std::optional<l001::InspectionRequest> inspection;
    if (command == "inspect") {
        if (argc < 4) {
            if (!json_diagnostics) std::cerr << "l001c: inspect requires symbol, callers, layout, or cost and a name\n";
            add_record("configuration", "inspect requires a query kind and name", "L001-CLI-001");
            return 2;
        }
        inspection.emplace();
        std::string_view query_kind = argv[2];
        if (query_kind == "symbol") inspection->kind = l001::InspectionKind::Symbol;
        else if (query_kind == "callers") inspection->kind = l001::InspectionKind::Callers;
        else if (query_kind == "layout") inspection->kind = l001::InspectionKind::Layout;
        else if (query_kind == "cost") inspection->kind = l001::InspectionKind::Cost;
        else {
            if (!json_diagnostics) std::cerr << "l001c: unknown inspection kind '" << query_kind << "'\n";
            add_record("configuration", "unknown inspection kind '" + std::string(query_kind) + "'", "L001-CLI-001");
            return 2;
        }
        inspection->query = argv[3];
        cursor = 4;
    } else if (cursor < argc && argv[cursor][0] != '-') {
        input = argv[cursor++];
        input_set = true;
    }
    std::filesystem::path output =
#ifdef _WIN32
        "a.exe";
#else
        "a.out";
#endif
    bool output_set = false;
    std::string cc =
#ifdef _WIN32
        "cl";
#else
        "clang";
#endif
    bool release = false;
    bool library = false;
    std::string c_lib;
    bool dump_hir = false;
    bool dump_interfaces = false;
    bool dump_metadata = false;
    int metadata_version = 1;
    bool metadata_version_set = false;
    bool incremental = false;
    bool dump_invalidation = false;
    bool test_json = false;
    std::string test_filter;
    std::string emit_kind = "c";
    std::string tensor_backend = "cpu";
    int timeout_ms = 120000;
    size_t output_limit = 1024 * 1024;
    std::vector<std::string> run_args;
    for (int i = cursor; i < argc; ++i) {
        std::string option = argv[i];
        if (option == "--" && command == "run") {
            for (++i; i < argc; ++i) run_args.emplace_back(argv[i]);
            break;
        }
        if (option == "-o" && i + 1 < argc) { output = argv[++i]; output_set = true; }
        else if (option == "--cc" && i + 1 < argc) cc = argv[++i];
        else if (option == "--tensor-backend" && (command == "build" || command == "run" || command == "test")) {
            if (i + 1 >= argc ||
                (std::string_view(argv[i + 1]) != "cpu" &&
                 std::string_view(argv[i + 1]) != "simd" &&
                 std::string_view(argv[i + 1]) != "blas" &&
                 std::string_view(argv[i + 1]) != "cuda")) {
                add_record("configuration", "--tensor-backend requires cpu, simd, blas, or cuda", "L001-CLI-001");
                if (!json_diagnostics) std::cerr << "l001c: --tensor-backend requires cpu, simd, blas, or cuda\n";
                return 2;
            }
            tensor_backend = argv[++i];
        }
        else if (option == "--release") release = true;
        else if (option == "--library") library = true;
        else if (option == "--c-lib" && command == "build") {
            if (i + 1 >= argc || (std::string_view(argv[i + 1]) != "shared" &&
                                  std::string_view(argv[i + 1]) != "static")) {
                add_record("configuration", "--c-lib requires shared or static", "L001-CLI-001");
                if (!json_diagnostics) std::cerr << "l001c: --c-lib requires shared or static\n";
                return 2;
            }
            c_lib = argv[++i];
        }
        else if (option == "--dump-hir" && command == "check") dump_hir = true;
        else if (option == "--dump-interfaces" && command == "check") dump_interfaces = true;
        else if (option == "--dump-metadata" && command == "check") dump_metadata = true;
        else if (option == "--metadata-version") {
            if (i + 1 >= argc || (std::string_view(argv[i + 1]) != "1" &&
                                  std::string_view(argv[i + 1]) != "2")) {
                add_record("configuration", "--metadata-version requires 1 or 2", "L001-CLI-001");
                if (!json_diagnostics) std::cerr << "l001c: --metadata-version requires 1 or 2\n";
                return 2;
            }
            metadata_version = argv[++i][0] - '0';
            metadata_version_set = true;
        }
        else if (option == "--incremental" &&
                 (command == "check" || command == "build" || command == "run" || command == "test")) incremental = true;
        else if (option == "--filter" && command == "test" && i + 1 < argc) test_filter = argv[++i];
        else if (option == "--json" && command == "test") test_json = true;
        else if (option == "--dump-invalidation" &&
                 (command == "check" || command == "build")) dump_invalidation = true;
        else if (option == "--kind" && command == "emit" && i + 1 < argc) emit_kind = argv[++i];
        else if (option == "--json" && inspection) { }
        else if (option == "--body" && inspection) inspection->include_body = true;
        else if (option == "--depth" && inspection && i + 1 < argc) {
            std::string_view value = argv[++i];
            unsigned parsed = 0;
            auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
            if (error != std::errc{} || end != value.data() + value.size() || parsed > 3)
                throw l001::ManifestError("--depth requires an integer from 0 to 3");
            inspection->depth = parsed;
        }
        else if (option == "--max-items" && inspection && i + 1 < argc)
            inspection->max_items = positive_number(argv[++i], 16, option);
        else if (option == "--max-body-bytes" && inspection && i + 1 < argc)
            inspection->max_body_bytes = positive_number(argv[++i], 65536, option);
        else if (inspection && !option.empty() && option.front() != '-' && !input_set) {
            input = option; input_set = true;
        }
        else if (option == "--timeout-ms" && i + 1 < argc)
            timeout_ms = positive_number(argv[++i], 600000, option);
        else if (option == "--max-output-bytes" && i + 1 < argc)
            output_limit = static_cast<size_t>(positive_number(argv[++i], 16 * 1024 * 1024, option));
        else {
            std::cerr << "l001c: unknown option '" << option << "'\n";
            add_record("configuration", "unknown option '" + option + "'", "L001-CLI-001");
            return 2;
        }
    }
    if (metadata_version_set && !inspection && !(command == "check" && dump_metadata)) {
        add_record("configuration", "--metadata-version requires check --dump-metadata or inspect",
                   "L001-CLI-001");
        if (!json_diagnostics)
            std::cerr << "l001c: --metadata-version requires check --dump-metadata or inspect\n";
        return 2;
    }
    if (inspection) inspection->metadata_version = metadata_version;
    if (command == "emit" && emit_kind != "hir" && emit_kind != "mir" &&
        emit_kind != "c" && emit_kind != "c-lib" && emit_kind != "c-header") {
        if (!json_diagnostics) std::cerr << "l001c: --kind requires hir, mir, c, c-lib, or c-header\n";
        add_record("configuration", "--kind requires hir, mir, c, c-lib, or c-header", "L001-CLI-001");
        return 2;
    }
    if (!c_lib.empty() && library) {
        add_record("configuration", "--c-lib cannot be combined with --library", "L001-CLI-001");
        if (!json_diagnostics) std::cerr << "l001c: --c-lib cannot be combined with --library\n";
        return 2;
    }
    if (library && command != "check" && command != "inspect" &&
        !(command == "emit" && (emit_kind == "hir" || emit_kind == "mir"))) {
        const std::string message = "--library supports check, inspect, edit, and emit --kind hir|mir only; native library emission is unsupported";
        if (!json_diagnostics) std::cerr << "l001c: " << message << '\n';
        add_record("configuration", message, "L001-CLI-001");
        return 2;
    }
    if (dump_metadata && (dump_hir || dump_interfaces)) {
        if (!json_diagnostics) std::cerr << "l001c: --dump-metadata must be used alone\n";
        add_record("configuration", "--dump-metadata must be used alone", "L001-CLI-001");
        return 2;
    }
    if (dump_invalidation && (!incremental || dump_metadata || dump_hir || dump_interfaces)) {
        add_record("configuration", "--dump-invalidation requires --incremental and no other dump option",
                   "L001-CLI-001");
        return 2;
    }
    std::optional<l001::ResolvedManifest> manifest;
    if (auto path = manifest_path(input); !path.empty()) {
        manifest = l001::resolve_manifest(path);
        input = manifest->entry;
        if (!output_set) output = manifest->root / "build" /
            (release || manifest->profile == "release" ? "release" : "debug") / manifest->name;
        if (manifest->profile == "release") release = true;
    }
    if (command == "run" && !manifest) {
        std::cerr << "l001c: run requires a manifest project\n";
        add_record("configuration", "run requires a manifest project", "L001-CLI-001");
        return 2;
    }
    if (incremental && !manifest && command != "test") {
        add_record("configuration", "--incremental requires a manifest project", "L001-CLI-001");
        if (!json_diagnostics) std::cerr << "l001c: --incremental requires a manifest project\n";
        return 2;
    }
    std::string source = read_file(input);
    std::optional<l001::ModuleBundle> module_bundle;
    std::optional<l001::InvalidationState> check_cache_state;
    l001::InvalidationResult check_changes;
    std::filesystem::path cache_root;
    try {
        module_bundle = l001::load_module_bundle(input, nullptr, manifest ? &*manifest : nullptr);
        if (module_bundle) source = module_bundle->source;
        if (incremental) {
            if (!module_bundle)
                throw l001::ManifestError("incremental mode requires an entry under src/");
            cache_root = manifest->root / "build" / ".l001-cache";
            if (command == "check") {
                auto context = cache_context_base(*manifest, release, cc) +
                    (library ? "mode=check-library\n" : "mode=check\n");
                check_cache_state = l001::capture_invalidation_state(*module_bundle, context);
                auto previous = read_invalidation_state(cache_root / "check-state-v1.txt");
                check_changes = l001::compare_invalidation(previous, *check_cache_state);
                auto marker = cache_root / "check" / (check_cache_state->key + ".ok");
                bool hit = previous && previous->key == check_cache_state->key &&
                    std::filesystem::is_regular_file(marker) &&
                    read_file(marker) == "l001-check-success-v1\n" + check_cache_state->key + "\n";
                if (hit && !dump_hir && !dump_interfaces && !dump_metadata) {
                    if (dump_invalidation) {
                        auto report = invalidation_report_json(*check_cache_state, check_changes, true, false);
                        if (json_diagnostics) emitted_invalidation_json = std::move(report);
                        else std::cout << report << '\n';
                    }
                    return 0;
                }
            }
        }
        SourceSnapshot snapshot(source, module_bundle ? "<linked modules>" : input.string());
        auto lexed = l001::lex(snapshot);
        auto cst = l001::parse_cst(std::move(lexed));
        if (!cst.errors.empty()) {
            for (const auto& error : cst.errors) {
                add_source_record(error.message, error.code, input, source, error.span,
                                  module_bundle ? &*module_bundle : nullptr);
                if (module_bundle) {
                    if (!json_diagnostics) std::cerr << module_bundle->diagnostic(error.span,
                        "[" + error.code + "]: " + error.message) << "\n";
                    continue;
                }
                size_t line = static_cast<size_t>(source_line(source, error.span));
                size_t line_start = error.span.start == 0 ? 0 : source.rfind('\n', error.span.start - 1);
                if (line_start == std::string::npos) line_start = 0; else ++line_start;
                if (!json_diagnostics)
                    std::cerr << input << ":" << line << ":" << (error.span.start - line_start + 1)
                              << ": error [" << error.code << "]: " << error.message << "\n";
            }
            return 1;
        }
        auto semantic = SemanticModel::build(snapshot, cst);
        semantic.analyze_effects(cst);
        bool c_lib_mode = !c_lib.empty() ||
            (command == "emit" && (emit_kind == "c-lib" || emit_kind == "c-header"));
        bool test_mode = command == "test";
        l001::check_program(cst, semantic, library, c_lib_mode, test_mode);
        auto mir = l001::lower_m0_mir(semantic, snapshot);
        l001::verify_mir(mir);
        if (inspection) {
            auto metadata = module_bundle
                ? l001::build_project_metadata(*module_bundle, input, snapshot, cst, semantic)
                : l001::build_symbol_metadata(snapshot, cst, semantic, true);
            auto result = l001::inspect_checked(*inspection, metadata, snapshot, cst, semantic,
                                                mir, module_bundle ? &*module_bundle : nullptr);
            if (json_diagnostics) emitted_inspection_json = result.json;
            else std::cout << result.json;
            if (result.status)
                add_record("source", result.message, result.code);
            return result.status;
        }
        if (command == "check") {
            if (dump_metadata) {
                auto metadata = module_bundle
                    ? l001::build_project_metadata(*module_bundle, input, snapshot, cst, semantic)
                    : l001::build_symbol_metadata(snapshot, cst, semantic, true);
                if (json_diagnostics) emitted_metadata_json = metadata.to_json(metadata_version);
                else std::cout << metadata.to_json(metadata_version);
            }
            if (dump_hir) (json_diagnostics ? std::cerr : std::cout) << semantic.dump();
            if (dump_interfaces && module_bundle)
                for (const auto& [name, hash] : module_bundle->interfaces)
                    (json_diagnostics ? std::cerr : std::cout)
                        << "module " << name << " interface=" << l001::module_hash_hex(hash) << "\n";
            if (check_cache_state) {
                auto marker = cache_root / "check" / (check_cache_state->key + ".ok");
                write_atomic(marker, "l001-check-success-v1\n" + check_cache_state->key + "\n");
                write_atomic(cache_root / "check-state-v1.txt",
                             l001::serialize_invalidation_state(*check_cache_state));
                if (dump_invalidation) {
                    auto report = invalidation_report_json(*check_cache_state, check_changes, false, true);
                    if (json_diagnostics) emitted_invalidation_json = std::move(report);
                    else std::cout << report << '\n';
                }
            }
            return 0;
        }
        if (command == "emit") {
            if (emit_kind == "hir") {
                auto generated = "l001-hir-v1\n" + semantic.dump();
                if (json_diagnostics) emitted_hir_json = std::move(generated);
                else std::cout << generated;
            } else if (emit_kind == "mir") {
                auto generated = l001::dump_mir(mir);
                if (json_diagnostics) emitted_mir_json = std::move(generated);
                else std::cout << generated;
            } else if (emit_kind == "c-header") {
                auto generated = l001::emit_mir_c_header(mir, snapshot);
                if (json_diagnostics) emitted_c_json = std::move(generated);
                else std::cout << generated;
            } else {
                auto generated = l001::emit_mir_c(mir, snapshot, emit_kind == "c-lib");
                if (json_diagnostics) emitted_c_json = std::move(generated);
                else std::cout << generated;
            }
            return 0;
        }
        if (test_mode) {
            struct TestCase {
                size_t index = 0;
                std::string module;
                std::string display;
                std::string stamp;
                std::string status = "pending";
                int exit_code = 0;
                long long elapsed_ms = 0;
                std::string stderr_text;
            };
            std::vector<TestCase> selected_tests;
            size_t test_index = 0;
            for (const auto& fn : mir.functions) {
                if (!fn.is_test) continue;
                TestCase tc;
                tc.index = test_index++;
                if (module_bundle) {
                    const auto* origin = module_bundle->origin_at(fn.origin.span);
                    tc.module = origin ? origin->module : semantic.module_name();
                    tc.display = fn.test_name;
                } else {
                    tc.module = semantic.module_name();
                    tc.display = tc.module + "::" + fn.test_name;
                }
                if (test_filter.empty() || tc.display.find(test_filter) != std::string::npos)
                    selected_tests.push_back(std::move(tc));
            }
            auto version = compiler_version(cc, timeout_ms, output_limit);
            if (version.status != 0 || version.stdout_text.empty()) {
                forward_process_output(version);
                add_record("toolchain", "native toolchain unavailable or timed out", "L001-TOOL-001");
                return version.was_cancelled ? 130 : 3;
            }
            std::string backend_ver = version.stdout_text.substr(0, version.stdout_text.find('\n'));
            std::filesystem::path test_cache_dir = manifest
                ? (manifest->root / ".l001-cache")
                : (std::filesystem::absolute(input).parent_path() / ".l001-cache");
            std::filesystem::path test_cache_file = test_cache_dir / "test-state-v1.txt";
            std::map<std::string, std::string> cached_stamps;
            if (incremental) {
                if (std::filesystem::is_regular_file(test_cache_file)) {
                    std::istringstream in(read_file(test_cache_file));
                    std::string line;
                    while (std::getline(in, line)) {
                        size_t tab = line.find('\t');
                        if (tab != std::string::npos && tab > 0)
                            cached_stamps[line.substr(tab + 1)] = line.substr(0, tab);
                    }
                }
                std::string ctx = manifest ? cache_context_base(*manifest, release, cc)
                    : ("compiler=" + l001::compiler_binary_hash() + "\nruntime=" +
                       l001::runtime_cache_epoch() + "\ncc=" + cc + "\nrelease=" +
                       (release ? "1" : "0") + "\n");
                ctx += "mode=test\ntensor_backend=" + tensor_backend + "\nbackend_version=" + backend_ver + "\n";
                auto module_transitive_hash = [&](const std::string& mod) -> std::string {
                    if (!module_bundle)
                        return l001::cache_hash("l001-test-stamp-v1", ctx + source);
                    std::set<std::string> visited;
                    std::vector<std::string> work{mod};
                    while (!work.empty()) {
                        std::string cur = std::move(work.back());
                        work.pop_back();
                        if (!visited.insert(cur).second) continue;
                        auto found = module_bundle->units.find(cur);
                        if (found == module_bundle->units.end()) continue;
                        for (const auto& imp : found->second.imports)
                            if (module_bundle->units.contains(imp)) work.push_back(imp);
                    }
                    std::string acc = ctx;
                    for (const auto& dep : visited) {
                        acc += "mod=" + dep + ":" +
                               l001::cache_hash("l001-module-source-v1", module_bundle->units.at(dep).source) + "\n";
                    }
                    return l001::cache_hash("l001-test-stamp-v1", acc);
                };
                std::map<std::string, std::string> mod_stamps;
                for (auto& tc : selected_tests) {
                    auto it = mod_stamps.find(tc.module);
                    if (it == mod_stamps.end())
                        it = mod_stamps.emplace(tc.module, module_transitive_hash(tc.module)).first;
                    tc.stamp = l001::cache_hash("l001-test-case-v1", it->second + "\n" + tc.display);
                    auto hit = cached_stamps.find(tc.display);
                    if (hit != cached_stamps.end() && hit->second == tc.stamp)
                        tc.status = "cached";
                }
            }
            bool need_run = false;
            for (const auto& tc : selected_tests)
                if (tc.status != "cached") { need_run = true; break; }
            std::filesystem::path runner_dir;
            bool cleanup_runner_dir = false;
            if (need_run) {
                if (manifest) {
                    runner_dir = manifest->root / "build" / "test-runner";
                    std::filesystem::create_directories(runner_dir);
                } else {
                    runner_dir = std::filesystem::temp_directory_path() /
                        ("l001-test-" + std::to_string(process_id()));
                    std::filesystem::create_directories(runner_dir);
                    cleanup_runner_dir = true;
                }
                bool msvc = is_msvc_compiler(cc);
                std::filesystem::path runner_bin = runner_dir / (msvc ? "runner.exe" : "runner");
                std::vector<std::filesystem::path> t_paths;
                if (module_bundle) {
                    t_paths = write_module_units(*module_bundle, mir, snapshot, runner_bin, false,
                                                 nullptr, l001::CEntryMode::TestRunner);
                } else {
                    std::filesystem::path c_file = runner_bin.string() + ".c";
                    write_file(c_file, l001::emit_mir_c(mir, snapshot, false, l001::CEntryMode::TestRunner));
                    t_paths.push_back(c_file);
                }
                std::vector<std::string> t_args = msvc
                    ? std::vector<std::string>{cc, "/nologo", "/std:c17", "/TC",
                                               release ? "/O2" : "/Od", "/fp:strict"}
                    : std::vector<std::string>{cc, "-std=c17", release ? "-O2" : "-O0",
                                               "-fno-fast-math", "-fno-unsafe-math-optimizations",
                                               "-ffp-contract=off"};
                if (tensor_backend == "simd")
                    t_args.push_back(msvc ? "/DL001_TENSOR_BACKEND_SIMD" : "-DL001_TENSOR_BACKEND_SIMD");
                else if (tensor_backend == "blas")
                    t_args.push_back(msvc ? "/DL001_TENSOR_BACKEND_BLAS" : "-DL001_TENSOR_BACKEND_BLAS");
                else if (tensor_backend == "cuda") {
                    bool cuda_ok = false;
#ifdef _WIN32
                    cuda_ok = std::filesystem::exists("C:\\Windows\\System32\\nvcuda.dll");
#else
                    for (const char* cand : {"/usr/lib/wsl/lib/libcuda.so.1",
                                             "/usr/lib/x86_64-linux-gnu/libcuda.so.1",
                                             "/usr/lib/aarch64-linux-gnu/libcuda.so.1",
                                             "/usr/lib64/libcuda.so.1",
                                             "/usr/lib/libcuda.so.1",
                                             "/usr/local/cuda/lib64/libcuda.so.1"})
                        if (std::filesystem::exists(cand)) { cuda_ok = true; break; }
#endif
                    if (!cuda_ok) {
                        add_record("configuration", "--tensor-backend cuda unavailable on this host (CUDA driver library not found)", "L001-CLI-001");
                        if (!json_diagnostics) std::cerr << "l001c: --tensor-backend cuda unavailable on this host (CUDA driver library not found)\n";
                        return 2;
                    }
                    t_args.push_back(msvc ? "/DL001_TENSOR_BACKEND_CUDA" : "-DL001_TENSOR_BACKEND_CUDA");
                }
                if (module_bundle) {
                    if (msvc) t_args.push_back("/I" + runner_bin.string() + ".units");
                    else { t_args.push_back("-I"); t_args.push_back(runner_bin.string() + ".units"); }
                }
                for (const auto& p : t_paths) t_args.push_back(p.string());
                if (manifest) {
                    for (const auto* pkg : l001::manifest_packages(*manifest)) {
                        for (const auto& native : pkg->native_sources)
                            t_args.push_back((pkg->root / native.path).string());
                        for (const auto& inc : pkg->native_include_dirs) {
                            auto p = (pkg->root / inc.path).string();
                            if (msvc) t_args.push_back("/I" + p);
                            else { t_args.push_back("-I"); t_args.push_back(std::move(p)); }
                        }
                    }
                    for (const auto* pkg : l001::manifest_packages(*manifest))
                        for (const auto& lib : pkg->native_libraries)
                            t_args.push_back(lib.local_file ? (pkg->root / lib.value).string() :
                                             msvc ? lib.value + ".lib" : "-l" + lib.value);
                }
                if (msvc) {
                    std::filesystem::path objs = runner_dir / "objects";
                    std::filesystem::create_directories(objs);
                    t_args.push_back("/Fo:" + objs.string() + std::string(1, std::filesystem::path::preferred_separator));
                    t_args.push_back("/Fe:" + runner_bin.string());
                } else {
                    bool uses_math = false;
                    for (const auto& fn : mir.functions)
                        for (const auto& blk : fn.blocks)
                            for (const auto& op : blk.operations)
                                if (op.kind == l001::MirOpKind::Tensor || op.kind == l001::MirOpKind::Json ||
                                    op.kind == l001::MirOpKind::Math) uses_math = true;
                    if (uses_math && std::find(t_args.begin(), t_args.end(), "-lm") == t_args.end())
                        t_args.push_back("-lm");
                    if (tensor_backend == "blas" &&
                        std::find(t_args.begin(), t_args.end(), "-lopenblas") == t_args.end() &&
                        std::find(t_args.begin(), t_args.end(), "-lblas") == t_args.end())
                        t_args.push_back("-lopenblas");
                    if (tensor_backend == "cuda" &&
                        std::find(t_args.begin(), t_args.end(), "-ldl") == t_args.end())
                        t_args.push_back("-ldl");
                    t_args.push_back("-o");
                    t_args.push_back(runner_bin.string());
                    if (std::filesystem::path(cc).filename().string().find("clang") != std::string::npos)
                        t_args.insert(t_args.begin() + 3, "-fuse-ld=lld");
                }
                auto built = process(t_args, timeout_ms, output_limit);
                if (built.status != 0 || !std::filesystem::is_regular_file(runner_bin)) {
                    forward_process_output(built, true);
                    if (cleanup_runner_dir) {
                        std::error_code ignored;
                        std::filesystem::remove_all(runner_dir, ignored);
                    }
                    add_record("toolchain", "native C compile or link failed for test runner", "L001-TOOL-002");
                    return built.was_cancelled ? 130 : 3;
                }
                for (auto& tc : selected_tests) {
                    if (tc.status == "cached") continue;
                    auto start = std::chrono::steady_clock::now();
                    auto res = process({std::filesystem::absolute(runner_bin).string(),
                                        std::to_string(tc.index)}, timeout_ms, output_limit);
                    auto end = std::chrono::steady_clock::now();
                    tc.elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
                    tc.exit_code = res.status;
                    tc.stderr_text = res.stderr_text;
                    if (res.status == 0 && !res.timed_out && !res.was_cancelled) {
                        tc.status = "passed";
                        if (incremental) cached_stamps[tc.display] = tc.stamp;
                    } else {
                        tc.status = "failed";
                        if (incremental) cached_stamps.erase(tc.display);
                    }
                }
                if (cleanup_runner_dir) {
                    std::error_code ignored;
                    std::filesystem::remove_all(runner_dir, ignored);
                }
                if (incremental) {
                    std::ostringstream cache_out;
                    for (const auto& [name, stamp] : cached_stamps)
                        cache_out << stamp << '\t' << name << '\n';
                    write_atomic(test_cache_file, cache_out.str());
                }
            }
            size_t n_passed = 0, n_failed = 0, n_cached = 0;
            for (const auto& tc : selected_tests) {
                if (tc.status == "passed") ++n_passed;
                else if (tc.status == "cached") ++n_cached;
                else ++n_failed;
            }
            if (test_json || json_diagnostics) {
                std::ostringstream js;
                js << "{\"schema_version\":1,\"status\":" << json_string(n_failed == 0 ? "ok" : "failed")
                   << ",\"total\":" << selected_tests.size()
                   << ",\"passed\":" << n_passed
                   << ",\"failed\":" << n_failed
                   << ",\"cached\":" << n_cached
                   << ",\"tests\":[";
                for (size_t i = 0; i < selected_tests.size(); ++i) {
                    const auto& tc = selected_tests[i];
                    if (i) js << ',';
                    js << "{\"module\":" << json_string(tc.module)
                       << ",\"name\":" << json_string(tc.display)
                       << ",\"status\":" << json_string(tc.status)
                       << ",\"exit_code\":" << tc.exit_code
                       << ",\"elapsed_ms\":" << tc.elapsed_ms
                       << ",\"stderr\":" << json_string(tc.stderr_text) << "}";
                }
                js << "]}\n";
                std::cout << js.str();
                edit_response_emitted = true;
            } else {
                for (const auto& tc : selected_tests) {
                    if (tc.status == "passed")
                        std::cout << "PASS   " << tc.display << " (" << tc.elapsed_ms << " ms)\n";
                    else if (tc.status == "cached")
                        std::cout << "CACHED " << tc.display << " (0 ms)\n";
                    else {
                        std::string detail = tc.stderr_text;
                        while (!detail.empty() && (detail.back() == '\n' || detail.back() == '\r'))
                            detail.pop_back();
                        std::cout << "FAIL   " << tc.display << " (exit " << tc.exit_code
                                  << ", " << tc.elapsed_ms << " ms)";
                        if (!detail.empty()) std::cout << ": " << detail;
                        std::cout << "\n";
                    }
                }
                std::cout << "summary: " << n_passed << " passed, " << n_failed << " failed, "
                          << n_cached << " cached (" << selected_tests.size() << " total)\n";
            }
            return n_failed == 0 ? 0 : 1;
        }
        std::vector<std::filesystem::path> c_paths;
        std::filesystem::path c_path = output.string() + ".c";
        std::filesystem::path header_path = output.string() + ".h";
        std::string c_header_text;
        if (module_bundle) {
            c_paths = write_module_units(*module_bundle, mir, snapshot, output, c_lib_mode, &c_header_text);
        } else {
            auto sections = l001::emit_mir_c_sections(mir, snapshot, false, {}, c_lib_mode);
            c_header_text = sections.c_header;
            std::string generated = sections.runtime_header + sections.prototypes;
            for (const auto& [symbol, definition] : sections.function_definitions) {
                (void)symbol;
                generated += definition;
            }
            write_file(c_path, generated + sections.entry_adapter);
            c_paths.push_back(c_path);
        }
        if (c_lib_mode) write_file(header_path, c_header_text);
        bool msvc = is_msvc_compiler(cc);
        bool is_shared_lib = c_lib == "shared";
        bool is_static_lib = c_lib == "static";
        std::vector<std::string> args = msvc
            ? std::vector<std::string>{cc, "/nologo", "/std:c17", "/TC",
                                       release ? "/O2" : "/Od", "/fp:strict"}
            : std::vector<std::string>{cc, "-std=c17", release ? "-O2" : "-O0",
                                       "-fno-fast-math", "-fno-unsafe-math-optimizations",
                                       "-ffp-contract=off"};
        if (is_shared_lib) {
            if (msvc) {
                args.push_back("/LD");
                args.push_back("/DL001_BUILDING_SHARED");
            } else {
                args.push_back("-shared");
                args.push_back("-fPIC");
                args.push_back("-fvisibility=hidden");
                args.push_back("-DL001_BUILDING_SHARED");
            }
        } else if (is_static_lib && !msvc) {
            args.push_back("-fPIC");
            args.push_back("-fvisibility=hidden");
        }
        if (tensor_backend == "simd")
            args.push_back(msvc ? "/DL001_TENSOR_BACKEND_SIMD" : "-DL001_TENSOR_BACKEND_SIMD");
        else if (tensor_backend == "blas")
            args.push_back(msvc ? "/DL001_TENSOR_BACKEND_BLAS" : "-DL001_TENSOR_BACKEND_BLAS");
        else if (tensor_backend == "cuda") {
            bool cuda_ok = false;
#ifdef _WIN32
            cuda_ok = std::filesystem::exists("C:\\Windows\\System32\\nvcuda.dll");
#else
            for (const char* cand : {"/usr/lib/wsl/lib/libcuda.so.1",
                                     "/usr/lib/x86_64-linux-gnu/libcuda.so.1",
                                     "/usr/lib/aarch64-linux-gnu/libcuda.so.1",
                                     "/usr/lib64/libcuda.so.1",
                                     "/usr/lib/libcuda.so.1",
                                     "/usr/local/cuda/lib64/libcuda.so.1"})
                if (std::filesystem::exists(cand)) { cuda_ok = true; break; }
#endif
            if (!cuda_ok) {
                add_record("configuration", "--tensor-backend cuda unavailable on this host (CUDA driver library not found)", "L001-CLI-001");
                if (!json_diagnostics) std::cerr << "l001c: --tensor-backend cuda unavailable on this host (CUDA driver library not found)\n";
                return 2;
            }
            args.push_back(msvc ? "/DL001_TENSOR_BACKEND_CUDA" : "-DL001_TENSOR_BACKEND_CUDA");
        }
        if (module_bundle) {
            if (msvc) args.push_back("/I" + output.string() + ".units");
            else { args.push_back("-I"); args.push_back(output.string() + ".units"); }
        }
        std::vector<std::string> compile_sources;
        for (const auto& path : c_paths) compile_sources.push_back(path.string());
        std::vector<std::string> include_flags;
        std::vector<std::string> link_libraries;
        if (manifest) {
            const auto packages = l001::manifest_packages(*manifest);
            for (const auto* package : packages) {
                for (const auto& native : package->native_sources)
                    compile_sources.push_back((package->root / native.path).string());
                for (const auto& include : package->native_include_dirs) {
                    auto path = (package->root / include.path).string();
                    if (msvc) include_flags.push_back("/I" + path);
                    else { include_flags.push_back("-I"); include_flags.push_back(std::move(path)); }
                }
            }
            for (const auto* package : packages)
                for (const auto& library : package->native_libraries)
                    link_libraries.push_back(library.local_file ? (package->root / library.value).string() :
                                             msvc ? library.value + ".lib" : "-l" + library.value);
        }
        if (!is_static_lib) {
            for (const auto& s : compile_sources) args.push_back(s);
            for (const auto& f : include_flags) args.push_back(f);
            for (const auto& l : link_libraries) args.push_back(l);
        } else {
            for (const auto& f : include_flags) args.push_back(f);
        }
        std::filesystem::path partial = output.string() + ".partial-" +
            std::to_string(process_id()) +
            (msvc ? (is_shared_lib ? ".dll" : is_static_lib ? ".lib" : ".exe") : "");
        if (!is_static_lib) {
            if (msvc) {
                std::filesystem::path objects = output.string() + ".objects";
                std::filesystem::create_directories(objects);
                args.push_back("/Fo:" + objects.string() + std::string(1, std::filesystem::path::preferred_separator));
                args.push_back("/Fe:" + partial.string());
                if (!is_shared_lib) {
                    std::filesystem::path utf8_manifest = output.string() + ".utf8.manifest";
                    write_file(utf8_manifest,
                        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                        "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">"
                        "<application xmlns=\"urn:schemas-microsoft-com:asm.v3\"><windowsSettings>"
                        "<activeCodePage xmlns=\"http://schemas.microsoft.com/SMI/2019/WindowsSettings\">"
                        "UTF-8</activeCodePage></windowsSettings></application></assembly>\n");
                    args.push_back("/link");
                    args.push_back("/MANIFEST:EMBED");
                    args.push_back("/MANIFESTINPUT:" + utf8_manifest.string());
                }
            }
            else {
                bool uses_tensor = false;
                for (const auto& fn : mir.functions)
                    for (const auto& blk : fn.blocks)
                        for (const auto& op : blk.operations)
                            if (op.kind == l001::MirOpKind::Tensor || op.kind == l001::MirOpKind::Json ||
                                op.kind == l001::MirOpKind::Math) uses_tensor = true;
                if (uses_tensor && std::find(args.begin(), args.end(), "-lm") == args.end())
                    args.push_back("-lm");
                if (tensor_backend == "blas" &&
                    std::find(args.begin(), args.end(), "-lopenblas") == args.end() &&
                    std::find(args.begin(), args.end(), "-lblas") == args.end())
                    args.push_back("-lopenblas");
                if (tensor_backend == "cuda" &&
                    std::find(args.begin(), args.end(), "-ldl") == args.end())
                    args.push_back("-ldl");
                args.push_back("-o");
                args.push_back(partial.string());
            }
            if (!msvc && std::filesystem::path(cc).filename().string().find("clang") != std::string::npos)
                args.insert(args.begin() + 3, "-fuse-ld=lld");
        }
        auto version = compiler_version(cc, timeout_ms, output_limit);
        if (version.status != 0 || version.stdout_text.empty()) {
            forward_process_output(version);
            if (version.timed_out) std::cerr << "l001c: native toolchain timed out\n";
            if (version.was_cancelled) std::cerr << "l001c: native toolchain cancelled\n";
            std::cerr << "l001c: native toolchain failed; generated C: " << c_path;
            if (module_bundle) std::cerr << ", " << output.string() << ".units";
            std::cerr << "\n";
            add_record("toolchain", "native toolchain unavailable or timed out", "L001-TOOL-001",
                       {}, {}, {}, {"generated C: " + c_path.string()});
            return version.was_cancelled ? 130 : 3;
        }
        std::string compiler_version = version.stdout_text.substr(0, version.stdout_text.find('\n'));
        std::optional<l001::InvalidationState> build_cache_state;
        l001::InvalidationResult build_changes;
        std::filesystem::path cached_binary;
        bool build_hit = false;
        std::string cached_bytes;
        if (incremental) {
            std::string context = cache_context_base(*manifest, release, cc) +
                (c_lib.empty() ? "mode=build\n" : "mode=build-c-lib-" + c_lib + "\n");
            context += "tensor_backend=" + tensor_backend + "\n";
            context += "backend_version=" + compiler_version + "\n";
            context += "output=" + std::filesystem::absolute(output).lexically_normal().string() + "\n";
            auto runtime_path = output.string() + ".units/l001_runtime.h";
            context += "runtime_header=" + l001::cache_hash("l001-runtime-header-v1",
                                                               read_file(runtime_path)) + "\n";
            for (size_t i = 0; i + 1 < args.size(); ++i)
                context += "arg=" + std::to_string(args[i].size()) + ":" + args[i] + "\n";
            build_cache_state = l001::capture_invalidation_state(*module_bundle, context);
            auto previous = read_invalidation_state(cache_root / "build-state-v1.txt");
            build_changes = l001::compare_invalidation(previous, *build_cache_state);
            cached_binary = cache_root / "build" / (build_cache_state->key + ".bin");
            auto digest = std::filesystem::path(cached_binary.string() + ".hash");
            if (previous && previous->key == build_cache_state->key &&
                std::filesystem::is_regular_file(cached_binary) &&
                std::filesystem::is_regular_file(digest)) {
                cached_bytes = read_file(cached_binary);
                build_hit = read_file(digest) ==
                    l001::cache_hash("l001-cached-binary-v1", cached_bytes) + "\n";
            }
        }
        ProcessResult result;
        if (build_hit) {
            write_file(partial, cached_bytes);
            if (!is_static_lib) {
                std::filesystem::permissions(partial,
                    std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
                    std::filesystem::perms::others_exec, std::filesystem::perm_options::add);
            }
        } else if (is_static_lib) {
            std::filesystem::path objects = output.string() + ".objects";
            std::filesystem::create_directories(objects);
            std::vector<std::string> obj_paths;
            for (size_t i = 0; i < compile_sources.size(); ++i) {
                std::filesystem::path obj = objects / ("unit_" + std::to_string(i) + (msvc ? ".obj" : ".o"));
                std::vector<std::string> c_args = args;
                if (msvc) {
                    c_args.push_back("/c");
                    c_args.push_back(compile_sources[i]);
                    c_args.push_back("/Fo:" + obj.string());
                } else {
                    c_args.push_back("-c");
                    c_args.push_back(compile_sources[i]);
                    c_args.push_back("-o");
                    c_args.push_back(obj.string());
                }
                result = process(c_args, timeout_ms, output_limit);
                forward_process_output(result, true);
                if (result.status != 0) break;
                obj_paths.push_back(obj.string());
            }
            if (result.status == 0) {
                std::vector<std::string> ar_args = msvc
                    ? std::vector<std::string>{"lib", "/NOLOGO", "/OUT:" + partial.string()}
                    : std::vector<std::string>{"ar", "rcs", partial.string()};
                for (const auto& o : obj_paths) ar_args.push_back(o);
                result = process(ar_args, timeout_ms, output_limit);
                forward_process_output(result, true);
            }
        } else {
            result = process(args, timeout_ms, output_limit);
            forward_process_output(result, true);
        }
        if (result.status != 0 || !std::filesystem::is_regular_file(partial)) {
            std::error_code ignored;
            std::filesystem::remove(partial, ignored);
            if (result.timed_out) std::cerr << "l001c: native toolchain timed out\n";
            if (result.was_cancelled) std::cerr << "l001c: native toolchain cancelled\n";
            std::cerr << "l001c: native toolchain failed; generated C: " << c_path;
            if (module_bundle) std::cerr << ", " << output.string() << ".units";
            std::cerr << "\n";
            add_record("toolchain", "native C compile or link failed", "L001-TOOL-002",
                       {}, {}, {}, {"generated C: " + c_path.string()});
            return result.was_cancelled ? 130 : 3;
        }
        std::filesystem::rename(partial, output);
        std::ostringstream metadata;
        metadata << "{\n  \"schema_version\": 1,\n  \"compiler_version\": \"0.1.0-m1\",\n"
                 << "  \"backend_version\": " << json_string(compiler_version) << ",\n"
                 << "  \"backend\": \"c17\",\n  \"tensor_backend\": "
                 << json_string(tensor_backend) << ",\n  \"target\": "
                 << json_string(manifest ? manifest->target : "host") << ",\n"
                 << "  \"profile\": " << json_string(release ? "release" : "debug") << ",\n"
                 << "  \"manifest_hash\": "
                 << json_string(manifest ? manifest->manifest_hash : "") << ",\n"
                 << "  \"entry_hash\": "
                 << json_string(manifest ? manifest->entry_hash :
                                l001::module_hash_hex(l001::module_hash(source))) << ",\n"
                 << "  \"source_hashes\": {";
        bool first_source = true;
        if (module_bundle) {
            for (const auto& [name, unit] : module_bundle->units) {
                (void)name;
                if (!first_source) metadata << ',';
                metadata << "\n    " << json_string(unit.path.string()) << ": "
                         << json_string(l001::module_hash_hex(l001::module_hash(unit.source)));
                first_source = false;
            }
        } else {
            metadata << "\n    " << json_string(input.string()) << ": "
                     << json_string(l001::module_hash_hex(l001::module_hash(source)));
        }
        auto recorded_args = args;
        if (!is_static_lib) recorded_args.back() = output.string();
        metadata << "\n  },\n  \"flags\": " << json_array(recorded_args)
                 << ",\n  \"artifact\": " << json_string(output.string())
                 << (c_lib_mode ? (",\n  \"header\": " + json_string(header_path.string())) : "")
                 << ",\n  \"lock_file\": "
                 << json_string(manifest ? (output.parent_path() / "l001.lock").string() : "")
                 << ",\n  \"generated_c\": [";
        for (size_t i = 0; i < c_paths.size(); ++i) {
            if (i) metadata << ',';
            metadata << json_string(c_paths[i].string());
        }
        metadata << "],\n  \"runtime_header\": "
                 << json_string(module_bundle ? output.string() + ".units/l001_runtime.h" : "")
                 << ",\n  \"module_header\": "
                 << json_string(module_bundle ? output.string() + ".units/l001_modules.h" : "")
                 << ",\n  \"ffi_trust_boundaries\": [";
        bool first_ffi = true;
        for (const auto& function : mir.functions) {
            if (!function.external) continue;
            if (!first_ffi) metadata << ',';
            metadata << json_string(function.name);
            first_ffi = false;
        }
        metadata << "],\n  \"ffi_assumptions\": "
                 << json_string("native definitions match declared C signatures and generated target layout; "
                                "native memory safety, lifetime, effects, and behavior are trusted")
                 << ",\n  \"native_input_hashes\": {";
        bool first_native = true;
        if (manifest) {
            std::map<std::string, std::string> native_hashes;
            auto add_hash = [&](const std::string& path, const std::string& hash) {
                auto [found, inserted] = native_hashes.emplace(path, hash);
                if (!inserted && found->second != hash)
                    throw l001::ManifestError("L001-CONFIG-005: native input changed during resolution: '" + path + "'");
            };
            for (const auto* package : l001::manifest_packages(*manifest)) {
                auto display = [&](const std::string& path) {
                    auto resolved = (package->root / path).lexically_normal();
                    auto relative = resolved.lexically_relative(manifest->root);
                    return !relative.empty() && *relative.begin() != std::filesystem::path("..")
                        ? relative.generic_string() : resolved.generic_string();
                };
                for (const auto& item : package->native_sources) add_hash(display(item.path), item.hash);
                for (const auto& item : package->native_include_dirs) add_hash(display(item.path), item.hash);
                for (const auto& item : package->native_libraries)
                    if (item.local_file) add_hash(display(item.value), item.content_hash);
            }
            for (const auto& [path, hash] : native_hashes) {
                if (!first_native) metadata << ',';
                metadata << "\n    " << json_string(path) << ": " << json_string(hash);
                first_native = false;
            }
        }
        metadata << "\n  },\n  \"dependency_hashes\": {";
        bool first_dependency = true;
        if (manifest) for (const auto& dependency : manifest->dependencies) {
            if (!first_dependency) metadata << ',';
            metadata << "\n    " << json_string(dependency.name) << ": "
                     << json_string(dependency.content_hash);
            first_dependency = false;
        }
        metadata << "\n  }\n}\n";
        write_atomic(output.string() + ".build.json", metadata.str());
        if (manifest) write_atomic(output.parent_path() / "l001.lock",
                                   manifest->lock_data(cc + " " + compiler_version));
        if (build_cache_state) {
            if (!build_hit) {
                auto bytes = read_file(output);
                write_atomic(cached_binary, bytes);
                write_atomic(cached_binary.string() + ".hash",
                             l001::cache_hash("l001-cached-binary-v1", bytes) + "\n");
            }
            write_atomic(cache_root / "build-state-v1.txt",
                         l001::serialize_invalidation_state(*build_cache_state));
            if (dump_invalidation) {
                auto report = invalidation_report_json(*build_cache_state, build_changes,
                                                       build_hit, true);
                if (json_diagnostics) emitted_invalidation_json = std::move(report);
                else std::cout << report << '\n';
            }
        }
        if (command == "run") {
            std::vector<std::string> child_args{std::filesystem::absolute(output).string()};
            child_args.insert(child_args.end(), run_args.begin(), run_args.end());
            auto child = process(child_args, timeout_ms, output_limit);
            if (json_diagnostics) {
                has_program_streams = true;
                program_stdout_base64 = base64_encode(child.stdout_text);
                program_stderr_base64 = base64_encode(child.stderr_text);
                program_stdout_truncated = child.stdout_truncated;
                program_stderr_truncated = child.stderr_truncated;
            } else forward_process_output(child);
            std::ostringstream execution;
            execution << "{\n  \"schema_version\": 1,\n  \"artifact\": "
                      << json_string(output.string()) << ",\n  \"status\": " << child.status
                      << ",\n  \"timed_out\": " << (child.timed_out ? "true" : "false")
                      << ",\n  \"cancelled\": " << (child.was_cancelled ? "true" : "false")
                      << ",\n  \"stdout_truncated\": "
                      << (child.stdout_truncated ? "true" : "false")
                      << ",\n  \"stderr_truncated\": "
                      << (child.stderr_truncated ? "true" : "false") << "\n}\n";
            write_atomic(output.string() + ".run.json", execution.str());
            if (child.timed_out) std::cerr << "l001c: program timed out\n";
            if (child.was_cancelled) std::cerr << "l001c: program cancelled\n";
            if (child.status != 0)
                add_record("runtime", "program exited with status " + std::to_string(child.status),
                           "L001-RUN-001", {}, {}, {}, {"artifact: " + output.string()});
            return child.status;
        }
        return 0;
    } catch (const Diagnostic& diagnostic) {
        add_source_record(diagnostic.what(), "L001-SRC-001", input, source, diagnostic.span,
                          module_bundle ? &*module_bundle : nullptr);
        if (module_bundle) {
            if (!json_diagnostics)
                std::cerr << module_bundle->diagnostic(diagnostic.span, diagnostic.what()) << "\n";
            return 1;
        }
        size_t line = static_cast<size_t>(source_line(source, diagnostic.span));
        size_t line_start = diagnostic.span.start == 0 ? 0 : source.rfind('\n', diagnostic.span.start - 1);
        if (line_start == std::string::npos) line_start = 0; else ++line_start;
        if (!json_diagnostics)
            std::cerr << input << ":" << line << ":" << (diagnostic.span.start - line_start + 1)
                      << ": error: " << diagnostic.what() << "\n";
        return 1;
    } catch (const l001::ModuleError& error) {
        std::string contents;
        if (error.has_span) {
            try { contents = read_file(error.path); } catch (...) { contents.clear(); }
        }
        add_record("source", error.message, error.code, error.path.string(),
                   error.has_span ? std::optional<Span>(error.span) : std::nullopt, contents);
        if (!json_diagnostics) std::cerr << error.what() << "\n";
        return 1;
    }
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    std::signal(SIGINT, cancel_handler);
    std::signal(SIGTERM, cancel_handler);
    std::vector<std::string> filtered;
    filtered.emplace_back(argc > 0 ? argv[0] : "l001c");
    bool child_arguments = false;
    for (int i = 1; i < argc; ++i) {
        std::string option = argv[i];
        if (!child_arguments && option == "--diagnostics") {
            if (i + 1 >= argc || (std::string_view(argv[i + 1]) != "text" &&
                                  std::string_view(argv[i + 1]) != "json")) {
                std::cerr << "l001c: --diagnostics requires text or json\n";
                add_record("configuration", "--diagnostics requires text or json", "L001-CLI-001");
                if (json_diagnostics) print_json_diagnostics(2);
                return 2;
            }
            json_diagnostics = std::string_view(argv[++i]) == "json";
            continue;
        }
        filtered.push_back(std::move(option));
        if (filtered.back() == "--") child_arguments = true;
    }
    std::vector<char*> arguments;
    for (auto& item : filtered) arguments.push_back(item.data());
    int status = 0;
    try { status = run(static_cast<int>(arguments.size()), arguments.data()); }
    catch (const l001::ManifestError& error) {
        if (!json_diagnostics) std::cerr << "l001c: " << error.what() << "\n";
        add_record("configuration", error.what(), "L001-CONFIG-001");
        status = 2;
    }
    catch (const std::filesystem::filesystem_error& error) {
        if (!json_diagnostics) std::cerr << "l001c: " << error.what() << "\n";
        add_record("configuration", error.what(), "L001-CONFIG-001");
        status = 2;
    }
    catch (const std::exception& error) {
        if (!json_diagnostics) std::cerr << "l001c: internal error: " << error.what() << "\n";
        add_record("internal", error.what(), "L001-INTERNAL-001");
        status = 4;
    }
    if (json_diagnostics && !edit_response_emitted) print_json_diagnostics(status);
    return status;
}
