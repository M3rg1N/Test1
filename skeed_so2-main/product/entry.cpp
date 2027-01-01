#include "overlay.h"

#ifdef _WINDLL

#include "../diagnostics/product_log.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ehdata_values.h>
#include <exception>
#include <typeinfo>

HANDLE hCurrentUIThread = nullptr;
static PVOID s_exceptionHandler = nullptr;
static volatile LONG s_loggingException = 0;
static wchar_t s_exceptionModulePath[32768];

static char* AppendText(char* destination, const char* text) noexcept
{
    while (*text)
        *destination++ = *text++;
    return destination;
}

static char* AppendHex(char* destination, std::uint64_t value, size_t digits) noexcept
{
    constexpr char hex[] = "0123456789ABCDEF";
    char* const end = destination + digits;
    while (digits) {
        destination[--digits] = hex[value & 0xF];
        value >>= 4;
    }
    return end;
}

struct CppExceptionDetails
{
    char typeName[256];
    char baseWhat[256];
};

static void CopyDiagnosticText(char (&destination)[256], const char* text, size_t available) noexcept
{
    size_t index = 0;
    for (; index < available && index < std::size(destination) - 1; ++index) {
        const char character = text[index];
        if (!character)
            break;
        destination[index] = character == '\r' || character == '\n' ? ' ' : character;
        destination[index + 1] = '\0';
    }
}

static bool ImageContains(size_t imageSize, size_t offset, size_t size) noexcept
{
    return offset != 0 && offset <= imageSize && size <= imageSize - offset;
}

static void DescribeCppException(const EXCEPTION_RECORD& record, CppExceptionDetails& details) noexcept
{
    static_assert(_EH_RELATIVE_TYPEINFO && EH_EXCEPTION_PARAMETERS == 4);
    if (record.NumberParameters != EH_EXCEPTION_PARAMETERS)
        return;
    const ULONG_PTR magic = record.ExceptionInformation[0];
    if (magic != EH_MAGIC_NUMBER1 && magic != EH_MAGIC_NUMBER2 && magic != EH_MAGIC_NUMBER3)
        return;

    const auto imageBase = record.ExceptionInformation[3];
    const auto throwAddress = record.ExceptionInformation[2];
    MEMORY_BASIC_INFORMATION memory{};
    if (!imageBase || throwAddress <= imageBase ||
        !VirtualQuery(reinterpret_cast<const void*>(imageBase), &memory, sizeof(memory)) ||
        memory.Type != MEM_IMAGE || reinterpret_cast<ULONG_PTR>(memory.AllocationBase) != imageBase ||
        memory.RegionSize < sizeof(IMAGE_DOS_HEADER))
        return;

    // The metadata belongs to the throwing image and can be stale or malformed.
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(imageBase);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE ||
            !ImageContains(memory.RegionSize, dos->e_lfanew, sizeof(IMAGE_NT_HEADERS)))
            return;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(imageBase + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR_MAGIC)
            return;
        const size_t imageSize = nt->OptionalHeader.SizeOfImage;
        if (!ImageContains(imageSize, throwAddress - imageBase, sizeof(ThrowInfo)))
            return;
        const auto* info = reinterpret_cast<const ThrowInfo*>(throwAddress);
        const size_t arrayOffset = info->pCatchableTypeArray;
        if (!ImageContains(imageSize, arrayOffset, sizeof(CatchableTypeArray)))
            return;
        const auto* types = reinterpret_cast<const CatchableTypeArray*>(imageBase + arrayOffset);
        const int count = types->nCatchableTypes;
        if (count < 1 || count > 64 || !ImageContains(imageSize, arrayOffset,
                sizeof(CatchableTypeArray) + static_cast<size_t>(count) * sizeof(types->arrayOfCatchableTypes[0])))
            return;

        for (int i = 0; i < count; ++i) {
            const size_t typeOffset = types->arrayOfCatchableTypes[i];
            if (!ImageContains(imageSize, typeOffset, sizeof(CatchableType)))
                break;
            const auto* type = reinterpret_cast<const CatchableType*>(imageBase + typeOffset);
            const size_t descriptorOffset = type->pType;
            constexpr size_t nameOffset = offsetof(TypeDescriptor, name);
            if (!ImageContains(imageSize, descriptorOffset, nameOffset + 1))
                break;
            const auto* descriptor = reinterpret_cast<const TypeDescriptor*>(imageBase + descriptorOffset);
            char name[256]{};
            CopyDiagnosticText(name, descriptor->name, imageSize - descriptorOffset - nameOffset);
            if (i == 0)
                std::memcpy(details.typeName, name, sizeof(name));

            if (std::strcmp(name, typeid(std::exception).raw_name()) == 0 && record.ExceptionInformation[1]) {
                const auto* object = reinterpret_cast<const char*>(record.ExceptionInformation[1]);
                const PMD& displacement = type->thisDisplacement;
                const char* base = object + displacement.mdisp;
                if (displacement.pdisp >= 0) {
                    const auto* table = *reinterpret_cast<const char* const*>(object + displacement.pdisp);
                    base += displacement.pdisp + static_cast<ptrdiff_t>(*reinterpret_cast<const int*>(table + displacement.vdisp));
                }
                const auto* exception = reinterpret_cast<const std::exception*>(base);
                // Calling an arbitrary what() override from VEH could execute application code.
                CopyDiagnosticText(details.baseWhat, exception->std::exception::what(), std::size(details.baseWhat));
                break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        details.baseWhat[0] = '\0';
    }
}

static void LogCppException(const EXCEPTION_RECORD& record, DWORD threadId) noexcept
{
    CppExceptionDetails details{};
    DescribeCppException(record, details);
    char line[640];
    char* end = AppendHex(AppendText(line, "VEH C++: thread_id=0x"), threadId, 8);
    end = AppendText(AppendText(end, " type="), details.typeName[0] ? details.typeName : "<unavailable>");
    if (record.NumberParameters == EH_EXCEPTION_PARAMETERS) {
        end = AppendHex(AppendText(end, " throw_info=0x"), record.ExceptionInformation[2], 16);
        end = AppendHex(AppendText(end, " throw_image=0x"), record.ExceptionInformation[3], 16);
    }
    if (details.baseWhat[0])
        end = AppendText(AppendText(end, " what_base="), details.baseWhat);
    *AppendText(end, "\r\n") = '\0';
    ProductLog::Write(line, 0);
}

static void LogExceptionModule(const void* address, DWORD threadId) noexcept
{
    char line[1152];
    char* end = AppendHex(AppendText(line, "VEH module: address=0x"), reinterpret_cast<std::uintptr_t>(address), 16);
    end = AppendHex(AppendText(end, " thread_id=0x"), threadId, 8);
    end = AppendText(end, " module=");

    HMODULE module = nullptr;
    if (address && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(address), &module)) {
        const DWORD length = GetModuleFileNameW(module, s_exceptionModulePath,
            static_cast<DWORD>(std::size(s_exceptionModulePath)));
        int nameBytes = 0;
        if (length && length < std::size(s_exceptionModulePath)) {
            const wchar_t* name = s_exceptionModulePath;
            for (const wchar_t* character = name; *character; ++character) {
                if (*character == L'\\' || *character == L'/')
                    name = character + 1;
            }
            constexpr size_t suffixSize = sizeof("+0x0000000000000000\r\n");
            nameBytes = WideCharToMultiByte(CP_UTF8, 0, name, -1, end,
                static_cast<int>(line + sizeof(line) - end - suffixSize), nullptr, nullptr);
        }
        end = nameBytes ? end + nameBytes - 1 : AppendText(end, "<unknown>");
        const auto rva = reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(module);
        end = AppendHex(AppendText(end, "+0x"), rva, 16);
    } else {
        end = AppendText(end, "<unknown>");
    }
    *AppendText(end, "\r\n") = '\0';
    ProductLog::Write(line, 0);
}

static LONG CALLBACK LogVectoredException(EXCEPTION_POINTERS* pointers) noexcept
{
    if (pointers && pointers->ExceptionRecord && InterlockedCompareExchange(&s_loggingException, 1, 0) == 0) {
        const DWORD lastError = GetLastError();
        const DWORD threadId = GetCurrentThreadId();
        const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
        char line[192];
        char* end = AppendHex(AppendText(line, "VEH: code=0x"), record.ExceptionCode, 8);
        end = AppendHex(AppendText(end, " address=0x"), reinterpret_cast<std::uintptr_t>(record.ExceptionAddress), 16);
        end = AppendHex(AppendText(end, " thread_id=0x"), threadId, 8);
        if (record.ExceptionCode == EH_EXCEPTION_NUMBER || record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
            if (record.NumberParameters >= 1)
                end = AppendHex(AppendText(end, " info0=0x"), record.ExceptionInformation[0], 16);
            if (record.NumberParameters >= 2)
                end = AppendHex(AppendText(end, " info1=0x"), record.ExceptionInformation[1], 16);
        }
        *AppendText(end, "\r\n") = '\0';

        // Keep the exception record even if the module lookup cannot complete.
        ProductLog::Write(line, 0);
        if (record.ExceptionCode == EH_EXCEPTION_NUMBER)
            LogCppException(record, threadId);
        LogExceptionModule(record.ExceptionAddress, threadId);
        SetLastError(lastError);
        InterlockedExchange(&s_loggingException, 0);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpReserved)
{
    if (fdwReason == DLL_PROCESS_ATTACH)
    {
        ProductLog::Initialize(hinstDLL);
        ProductLog::Trace(0, "DllMain attach: module=%p", static_cast<void*>(hinstDLL));

        const DWORD attachError = GetLastError();
        s_exceptionHandler = AddVectoredExceptionHandler(1, LogVectoredException);
        const DWORD handlerError = GetLastError();
        ProductLog::Trace(0, "DllMain attach: AddVectoredExceptionHandler handler=%p last_error=%lu",
            s_exceptionHandler, handlerError);
        SetLastError(attachError);

        DisableThreadLibraryCalls(hinstDLL);
        UI::hCurrentModule = hinstDLL;
        ProductLog::Trace(0, "DllMain attach: CreateThread before");
        hCurrentUIThread = CreateThread(nullptr, NULL, (LPTHREAD_START_ROUTINE)UI::Render, nullptr, NULL, nullptr);
        const DWORD threadError = GetLastError();
        ProductLog::Trace(0, "DllMain attach: CreateThread after: thread=%p last_error=%lu", hCurrentUIThread, threadError);
    }

    if (fdwReason == DLL_PROCESS_DETACH) {
        ProductLog::Trace(0, "DllMain detach: TerminateThread before: thread=%p process_exit=%d",
            hCurrentUIThread, lpReserved != nullptr);
        const BOOL terminated = TerminateThread(hCurrentUIThread, 0);
        const DWORD threadError = GetLastError();
        ProductLog::Trace(0, "DllMain detach: TerminateThread after: ok=%d last_error=%lu", terminated, threadError);

        if (s_exceptionHandler)
            RemoveVectoredExceptionHandler(s_exceptionHandler);
        SetLastError(threadError);
    }

    return TRUE;
}

#else

int WINAPI wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPWSTR lpCmdLine, _In_ int nShowCmd)
{
    UI::Render();

    return 0;
}

#endif
