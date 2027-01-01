#pragma once

#include <Windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>

namespace ProductLog
{
    inline constexpr DWORD normalWaitMs = 250;
    inline constexpr wchar_t mutexName[] = L"Global\\getero.product.log";
    inline wchar_t path[32768]{};
    inline volatile LONG ownerThreadId = 0;

    inline void Initialize(HMODULE module) noexcept
    {
        const DWORD lastError = GetLastError();
        constexpr wchar_t fileName[] = L"product.log";
        const DWORD length = GetModuleFileNameW(module, path, static_cast<DWORD>(std::size(path)));
        wchar_t* separator = length && length < std::size(path) ? std::wcsrchr(path, L'\\') : nullptr;
        if (separator && static_cast<size_t>(separator + 1 - path) + std::size(fileName) <= std::size(path))
            std::wmemcpy(separator + 1, fileName, std::size(fileName));
        else
            path[0] = L'\0';
        SetLastError(lastError);
    }

    inline bool Write(const char* line, DWORD waitMs = normalWaitMs) noexcept
    {
        const DWORD lastError = GetLastError();
        const auto threadId = static_cast<LONG>(GetCurrentThreadId());
        bool written = false;
        bool flushFailed = false;

        // A vectored exception can interrupt the thread that already owns this mutex.
        if (path[0] && InterlockedCompareExchange(&ownerThreadId, 0, 0) != threadId) {
            HANDLE mutex = CreateMutexExW(nullptr, mutexName, 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
            if (mutex) {
                const DWORD wait = WaitForSingleObject(mutex, waitMs);
                if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
                    InterlockedExchange(&ownerThreadId, threadId);
                    HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
                    if (file != INVALID_HANDLE_VALUE) {
                        const size_t size = std::strlen(line);
                        DWORD bytes = 0;
                        if (size <= MAXDWORD)
                            written = WriteFile(file, line, static_cast<DWORD>(size), &bytes, nullptr) && bytes == size;
                        flushFailed = !FlushFileBuffers(file);
                        CloseHandle(file);
                    }
                    InterlockedExchange(&ownerThreadId, 0);
                    ReleaseMutex(mutex);
                }
                CloseHandle(mutex);
            }
        }

        if (!written)
            OutputDebugStringA(line);
        if (flushFailed)
            OutputDebugStringA("product.log: FlushFileBuffers failed\r\n");
        SetLastError(lastError);
        return written;
    }

    inline void TraceV(DWORD waitMs, const char* format, va_list args) noexcept
    {
        const DWORD lastError = GetLastError();
        char line[512];
        const int length = std::vsnprintf(line, sizeof(line) - 2, format, args);
        if (length >= 0) {
            const size_t end = static_cast<size_t>(length) < sizeof(line) - 2
                ? static_cast<size_t>(length) : sizeof(line) - 3;
            std::memcpy(line + end, "\r\n", 3);
            Write(line, waitMs);
        }
        SetLastError(lastError);
    }

    inline void Trace(DWORD waitMs, const char* format, ...) noexcept
    {
        va_list args;
        va_start(args, format);
        TraceV(waitMs, format, args);
        va_end(args);
    }
}
