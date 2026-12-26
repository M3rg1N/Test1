#include "process_memory.hpp"
#include <TlHelp32.h>
#include <algorithm>
#include <array>
#include <limits>
#include <vector>

namespace bs {
static_assert(sizeof(std::uintptr_t) == 8, "Use an x64 build");
namespace {
std::uint64_t Time(const FILETIME& time) {
    return (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}
std::wstring Basename(const std::wstring& path) {
    const auto position = path.find_last_of(L"\\/");
    return position == std::wstring::npos ? path : path.substr(position + 1);
}
}
bool ProcessMemory::Fail(MemoryErrorCode code, DWORD windowsCode, const wchar_t* message) {
    error_ = {code, windowsCode, message};
    return false;
}
std::optional<ProcessMemory> ProcessMemory::Open(std::optional<DWORD> requestedPid,
    MemoryError& error, const std::wstring& expectedName) {
    error = {};
    auto failure = [&](MemoryErrorCode code, DWORD win, const wchar_t* text) -> std::optional<ProcessMemory> {
        error = {code, win, text}; return {};
    };
    DWORD pid{};
    if (requestedPid) {
        if (!*requestedPid) return failure(MemoryErrorCode::ProcessNotFound, ERROR_INVALID_PARAMETER, L"Нулевой PID недопустим");
        pid = *requestedPid;
    } else {
        // Сначала перечисляем процессы, затем повторно проверяем имя по открытому дескриптору.
        UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if (!snapshot) return failure(MemoryErrorCode::WindowsError, GetLastError(), L"Не удалось получить список процессов");
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (!Process32FirstW(snapshot.get(), &entry))
            return failure(MemoryErrorCode::WindowsError, GetLastError(), L"Не удалось прочитать список процессов");
        do {
            if (_wcsicmp(entry.szExeFile, expectedName.c_str()) == 0) {
                if (pid) return failure(MemoryErrorCode::AmbiguousProcess, ERROR_MORE_DATA, L"Найдено несколько процессов; укажи --pid");
                pid = entry.th32ProcessID;
            }
        } while (Process32NextW(snapshot.get(), &entry));
        if (GetLastError() != ERROR_NO_MORE_FILES)
            return failure(MemoryErrorCode::WindowsError, GetLastError(), L"Перечисление процессов прервано");
        if (!pid) return failure(MemoryErrorCode::ProcessNotFound, ERROR_NOT_FOUND, L"Процесс не найден");
    }
    ProcessMemory memory;
    // Только запрошенные права: без записи, внедрения и изменения привилегий.
    memory.process_ = UniqueHandle(OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid));
    if (!memory.process_) {
        const auto win = GetLastError();
        return failure(win == ERROR_ACCESS_DENIED ? MemoryErrorCode::AccessDenied :
            win == ERROR_INVALID_PARAMETER ? MemoryErrorCode::ProcessNotFound : MemoryErrorCode::WindowsError,
            win, L"OpenProcess завершился ошибкой");
    }
    std::array<wchar_t, 32768> path{};
    DWORD length = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(memory.process_.get(), 0, path.data(), &length))
        return failure(MemoryErrorCode::WindowsError, GetLastError(), L"Не удалось получить путь процесса");
    memory.identity_.imagePath.assign(path.data(), length);
    if (_wcsicmp(Basename(memory.identity_.imagePath).c_str(), expectedName.c_str()) != 0)
        return failure(MemoryErrorCode::InvalidProcess, ERROR_INVALID_DATA, L"PID принадлежит другому исполняемому файлу");
    USHORT processMachine{}, nativeMachine{};
    if (!IsWow64Process2(memory.process_.get(), &processMachine, &nativeMachine))
        return failure(MemoryErrorCode::WindowsError, GetLastError(), L"IsWow64Process2 завершился ошибкой");
    if (processMachine != IMAGE_FILE_MACHINE_UNKNOWN || nativeMachine != IMAGE_FILE_MACHINE_AMD64)
        return failure(MemoryErrorCode::InvalidProcess, ERROR_BAD_EXE_FORMAT, L"Нужен нативный x64-процесс на x64 Windows");
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(memory.process_.get(), &creation, &exit, &kernel, &user))
        return failure(MemoryErrorCode::WindowsError, GetLastError(), L"Не удалось получить время создания процесса");
    memory.identity_.pid = pid;
    memory.identity_.creationTime = Time(creation);
    if (!memory.Alive()) { error = memory.error_; return {}; }

    // PE-идентичность измеряется в текущем процессе; это не утверждение о совместимости сборки BlueStacks.
    UniqueHandle modules;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        modules = UniqueHandle(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid));
        if (modules || GetLastError() != ERROR_BAD_LENGTH) break;
    }
    if (!modules) return failure(MemoryErrorCode::WindowsError, GetLastError(), L"Не удалось получить список модулей");
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    if (!Module32FirstW(modules.get(), &module))
        return failure(MemoryErrorCode::WindowsError, GetLastError(), L"Не удалось прочитать основной модуль");
    if (_wcsicmp(module.szModule, expectedName.c_str()) != 0 || !module.modBaseAddr || !module.modBaseSize)
        return failure(MemoryErrorCode::InvalidProcess, ERROR_INVALID_DATA, L"Основной модуль не соответствует процессу");
    memory.identity_.imageBase = reinterpret_cast<std::uintptr_t>(module.modBaseAddr);
    memory.identity_.imageSize = module.modBaseSize;
    const auto dos = memory.Read<IMAGE_DOS_HEADER>(memory.identity_.imageBase);
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) ||
        module.modBaseSize < sizeof(IMAGE_NT_HEADERS64) ||
        static_cast<DWORD>(dos->e_lfanew) > module.modBaseSize - sizeof(IMAGE_NT_HEADERS64))
        return failure(MemoryErrorCode::InvalidProcess, ERROR_BAD_EXE_FORMAT, L"Некорректный DOS/PE-заголовок");
    const auto nt = memory.Read<IMAGE_NT_HEADERS64>(memory.identity_.imageBase + static_cast<DWORD>(dos->e_lfanew));
    if (!nt || nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || nt->OptionalHeader.SizeOfImage != module.modBaseSize)
        return failure(MemoryErrorCode::InvalidProcess, ERROR_BAD_EXE_FORMAT, L"Некорректная идентичность основного PE-модуля");
    memory.identity_.imageTimestamp = nt->FileHeader.TimeDateStamp;
    return memory;
}
bool ProcessMemory::Alive() {
    if (!process_) return Fail(MemoryErrorCode::ProcessNotFound, ERROR_INVALID_HANDLE, L"Процесс не открыт");
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(process_.get(), &creation, &exit, &kernel, &user))
        return Fail(MemoryErrorCode::WindowsError, GetLastError(), L"GetProcessTimes завершился ошибкой");
    if (Time(exit) != 0 || Time(creation) != identity_.creationTime)
        return Fail(MemoryErrorCode::ProcessExited, ERROR_PROCESS_ABORTED, L"Процесс завершился или идентичность изменилась");
    error_ = {};
    return true;
}
bool ProcessMemory::Readable(const MEMORY_BASIC_INFORMATION& mbi) {
    if (mbi.State != MEM_COMMIT || (mbi.Protect & PAGE_GUARD) != 0) return false;
    switch (mbi.Protect & 0xffu) {
    case PAGE_READONLY: case PAGE_READWRITE: case PAGE_WRITECOPY:
    case PAGE_EXECUTE_READ: case PAGE_EXECUTE_READWRITE: case PAGE_EXECUTE_WRITECOPY: return true;
    default: return false;
    }
}
bool ProcessMemory::Query(std::uintptr_t address, MEMORY_BASIC_INFORMATION& information) {
    if (!Alive()) return false;
    if (VirtualQueryEx(process_.get(), reinterpret_cast<LPCVOID>(address), &information, sizeof(information)) != sizeof(information)) {
        const auto win = GetLastError();
        if (!Alive()) return false;
        return Fail(MemoryErrorCode::InvalidAddress, win, L"VirtualQueryEx не описывает адрес");
    }
    return true;
}
bool ProcessMemory::ReadBytes(std::uintptr_t address, std::span<std::byte> destination) {
    if (!Alive()) return false;
    if (destination.empty()) return true;
    if (!address || destination.size() > (std::numeric_limits<std::uintptr_t>::max)() - address)
        return Fail(MemoryErrorCode::InvalidAddress, ERROR_INVALID_ADDRESS, L"Нулевой адрес или переполнение диапазона");
    const auto end = address + destination.size();
    for (auto cursor = address; cursor < end;) {
        MEMORY_BASIC_INFORMATION information{};
        if (!Query(cursor, information)) return false;
        const auto base = reinterpret_cast<std::uintptr_t>(information.BaseAddress);
        if (!Readable(information) || information.RegionSize > (std::numeric_limits<std::uintptr_t>::max)() - base ||
            base + information.RegionSize <= cursor)
            return Fail(MemoryErrorCode::InvalidAddress, ERROR_NOACCESS, L"Диапазон содержит недоступные страницы");
        cursor = (std::min)(end, base + information.RegionSize);
    }
    SIZE_T transferred{};
    const BOOL success = ReadProcessMemory(process_.get(), reinterpret_cast<LPCVOID>(address),
        destination.data(), destination.size(), &transferred);
    const DWORD win = success ? ERROR_SUCCESS : GetLastError();
    if (!success || transferred != destination.size()) {
        if (!Alive()) return false;
        const auto code = transferred != 0 || win == ERROR_PARTIAL_COPY ? MemoryErrorCode::PartialRead :
            win == ERROR_ACCESS_DENIED ? MemoryErrorCode::AccessDenied : MemoryErrorCode::InvalidAddress;
        return Fail(code, win == ERROR_SUCCESS ? ERROR_PARTIAL_COPY : win, L"ReadProcessMemory не прочитал весь диапазон");
    }
    // При завершении процесса одновременно с чтением результат не публикуется.
    return Alive();
}
}
