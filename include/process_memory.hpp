#pragma once
#include <Windows.h>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <type_traits>

namespace bs {
enum class MemoryErrorCode { None, ProcessNotFound, AmbiguousProcess, AccessDenied, ProcessExited,
    InvalidAddress, PartialRead, InvalidProcess, WindowsError };
struct MemoryError {
    MemoryErrorCode code{MemoryErrorCode::None};
    DWORD windowsCode{};
    std::wstring message;
};
class UniqueHandle {
public:
    explicit UniqueHandle(HANDLE value = nullptr) noexcept : value_(value) {}
    ~UniqueHandle() { reset(); }
    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    UniqueHandle(UniqueHandle&& other) noexcept : value_(other.release()) {}
    UniqueHandle& operator=(UniqueHandle&& other) noexcept { if (this != &other) { reset(); value_ = other.release(); } return *this; }
    HANDLE get() const noexcept { return value_; }
    explicit operator bool() const noexcept { return value_ && value_ != INVALID_HANDLE_VALUE; }
private:
    HANDLE release() noexcept { const auto h = value_; value_ = nullptr; return h; }
    void reset() noexcept { if (*this) CloseHandle(value_); value_ = nullptr; }
    HANDLE value_;
};
struct ProcessIdentity {
    DWORD pid{};
    std::uint64_t creationTime{};
    std::wstring imagePath;
    std::uintptr_t imageBase{};
    DWORD imageSize{}, imageTimestamp{};
};
class ProcessMemory {
public:
    // При нескольких инстансах BlueStacks нужен PID: первый попавшийся не выбирается.
    static std::optional<ProcessMemory> Open(std::optional<DWORD> pid, MemoryError& error,
        const std::wstring& expectedName = L"HD-Player.exe");
    ProcessMemory(ProcessMemory&&) noexcept = default;
    ProcessMemory& operator=(ProcessMemory&&) noexcept = default;
    ProcessMemory(const ProcessMemory&) = delete;
    ProcessMemory& operator=(const ProcessMemory&) = delete;

    bool ReadBytes(std::uintptr_t address, std::span<std::byte> destination);
    template<class T> requires (std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>)
    std::optional<T> Read(std::uintptr_t address) {
        // Частичное чтение никогда не превращается в частично заполненное значение T.
        T value{};
        if (!ReadBytes(address, std::as_writable_bytes(std::span(&value, 1)))) return {};
        return value;
    }
    bool Alive();
    bool Query(std::uintptr_t address, MEMORY_BASIC_INFORMATION& information);
    static bool Readable(const MEMORY_BASIC_INFORMATION& information);
    const MemoryError& LastError() const noexcept { return error_; }
    const ProcessIdentity& Identity() const noexcept { return identity_; }
private:
    ProcessMemory() = default;
    bool Fail(MemoryErrorCode code, DWORD windowsCode, const wchar_t* message);
    UniqueHandle process_;
    ProcessIdentity identity_;
    MemoryError error_;
};
}
