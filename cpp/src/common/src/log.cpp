#include "dsh/common/log.h"
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <spdlog/sinks/base_sink.h>
#include <spdlog/spdlog.h>

#include "dsh/common/paths.h"
#include "dsh/common/utf8.h"

namespace dsh::common::log {
namespace {

constexpr const char* kLoggerName = "dsh-pet-ng";
constexpr std::size_t kMaxWriteChunk = 0xFFFFFFFFu;

std::shared_ptr<spdlog::logger> g_logger;
std::filesystem::path g_log_file;
bool g_initialized = false;

// 自己实现文件 sink 而不是用 spdlog 的 basic_file_sink：后者用 std::fopen 打开
// 窄字符串路径，Windows 上对非 ANSI 字符（中文用户名）会打不开。这里用
// CreateFileW 打开宽路径，日志内容仍按 UTF-8 字节写入，和 legacy app.log 一致。
class Utf8FileSink final : public spdlog::sinks::base_sink<std::mutex> {
public:
    Utf8FileSink(std::filesystem::path file_path, std::uint64_t max_bytes, unsigned max_files)
        : path_(std::move(file_path)), max_bytes_(max_bytes), max_files_(std::max(1u, max_files)) {
        OpenFile();
    }

    ~Utf8FileSink() override {
        CloseFile();
    }

    bool is_open() const {
        return handle_ != INVALID_HANDLE_VALUE;
    }

protected:
    void sink_it_(const spdlog::details::log_msg& msg) override {
        spdlog::memory_buf_t buffer;
        this->formatter_->format(msg, buffer);
        const std::size_t incoming = buffer.size();
        if (incoming == 0) {
            return;
        }
        if (max_bytes_ > 0 && written_ + incoming > max_bytes_ && written_ > 0) {
            RotateFile();
        }
        if (handle_ == INVALID_HANDLE_VALUE) {
            return;
        }
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(incoming, kMaxWriteChunk));
        if (!::WriteFile(handle_, buffer.data(), chunk, &written, nullptr)) {
            return;
        }
        written_ += static_cast<std::uint64_t>(written);
    }

    void flush_() override {
        if (handle_ != INVALID_HANDLE_VALUE) {
            ::FlushFileBuffers(handle_);
        }
    }

private:
    std::filesystem::path NumberedPath(unsigned index) const {
        auto numbered = path_;
        numbered += L"." + std::to_wstring(index);
        return numbered;
    }

    void OpenFile() {
        handle_ = ::CreateFileW(path_.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            return;
        }
        LARGE_INTEGER size{};
        if (::GetFileSizeEx(handle_, &size)) {
            written_ = static_cast<std::uint64_t>(size.QuadPart);
        }
    }

    void CloseFile() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
        written_ = 0;
    }

    void RotateFile() {
        CloseFile();
        std::error_code error;
        if (max_files_ > 1) {
            std::filesystem::remove(NumberedPath(max_files_), error);
            for (unsigned index = max_files_; index > 1; --index) {
                std::filesystem::rename(NumberedPath(index - 1), NumberedPath(index), error);
            }
        }
        std::filesystem::remove(NumberedPath(1), error);
        std::filesystem::rename(path_, NumberedPath(1), error);
        OpenFile();
    }

    std::filesystem::path path_;
    std::uint64_t max_bytes_ = 0;
    unsigned max_files_ = 1;
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    std::uint64_t written_ = 0;
};

// 调试输出：没有控制台时（双击启动）唯一能看的地方是调试器与 DebugView。
class DebugOutputSink final : public spdlog::sinks::base_sink<std::mutex> {
protected:
    void sink_it_(const spdlog::details::log_msg& msg) override {
        spdlog::memory_buf_t buffer;
        this->formatter_->format(msg, buffer);
        const std::string_view text(buffer.data(), buffer.size());
        const std::wstring wide = WideFromUtf8(text);
        ::OutputDebugStringW(wide.c_str());
    }

    void flush_() override {}
};

}  // namespace

bool Initialize(const LogOptions& options, std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (options.directory.empty()) {
        if (error != nullptr) {
            *error = "log directory is empty";
        }
        return false;
    }

    std::error_code directory_error;
    std::filesystem::create_directories(options.directory, directory_error);
    if (directory_error) {
        if (error != nullptr) {
            *error = "cannot create log directory " + PathToUtf8(options.directory) + ": " +
                     directory_error.message();
        }
        return false;
    }

    const auto file_path = options.directory / std::filesystem::path(options.fileName);
    std::vector<spdlog::sink_ptr> sinks;
    bool file_ready = false;
    try {
        auto file_sink = std::make_shared<Utf8FileSink>(file_path, options.maxFileBytes, options.maxFiles);
        file_ready = file_sink->is_open();
        sinks.push_back(std::move(file_sink));
    } catch (const std::exception& exception) {
        if (error != nullptr) {
            *error = std::string("cannot open log file: ") + exception.what();
        }
    }
    sinks.push_back(std::make_shared<DebugOutputSink>());

    auto logger = std::make_shared<spdlog::logger>(kLoggerName, sinks.begin(), sinks.end());
    logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] [%t] %v");
    logger->set_level(spdlog::level::info);
    logger->flush_on(spdlog::level::info);

    spdlog::drop(kLoggerName);
    spdlog::register_logger(logger);
    g_logger = std::move(logger);
    g_log_file = file_path;
    g_initialized = true;

    if (!file_ready) {
        if (error != nullptr) {
            *error = "log file is not writable: " + PathToUtf8(file_path);
        }
        return false;
    }
    return true;
}

void Shutdown() {
    if (g_logger) {
        g_logger->flush();
    }
    spdlog::drop(kLoggerName);
    g_logger.reset();
    g_log_file.clear();
    g_initialized = false;
}

bool IsInitialized() {
    return g_initialized;
}

std::filesystem::path LogFilePath() {
    return g_log_file;
}

spdlog::logger& Logger() {
    if (g_logger) {
        return *g_logger;
    }
    return *spdlog::default_logger();
}

void DebugPrint(std::wstring_view text) {
    std::wstring line(text);
    line.append(L"\r\n");
    ::OutputDebugStringW(line.c_str());
}

}  // namespace dsh::common::log
