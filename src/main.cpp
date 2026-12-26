#include "guest_mapping.hpp"
#include "scanner.hpp"
#include <array>
#include <exception>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <io.h>
#include <limits>
#include <map>
#include <string>

namespace {
void Usage() {
    std::wcout << L"bs_memory identity [--pid N]\n"
        L"bs_memory scan [--pid N] [--max-bytes N] [--timeout-ms N] [--begin VA --end VA]\n"
        L"bs_memory probe --mapping FILE [--pid N] [--offset ELF_VADDR]\n"
        L"Числа: десятичные либо 0xHEX. --offset: ELF virtual address, не file offset.\n"
        L"Без --offset probe читает uint32_t ELF magic по вычисленному смещению заголовка.\n";
}
void PrintError(const bs::MemoryError& error) {
    std::wcerr << error.message << L" (category=" << static_cast<int>(error.code)
        << L", Win32=" << error.windowsCode << L")\n";
}
void PrintIdentity(const bs::ProcessIdentity& id) {
    std::wcout << L"host_pid " << std::dec << id.pid << L"\nhost_creation " << id.creationTime
        << L"\nhost_image_size " << id.imageSize << L"\nhost_image_timestamp " << id.imageTimestamp
        << L"\nhost_image_base 0x" << std::hex << id.imageBase << L"\npath " << id.imagePath << L"\n" << std::dec;
}
void PrintSegments(const bs::ElfImage& image) {
    std::wcout << L"ELF" << (image.is64 ? 64 : 32) << L", e_machine=" << image.machine << L"\n";
    for (const auto& s : image.segments) if (s.type == 1) {
        std::wcout << L"  PT_LOAD " << ((s.flags & 4) ? L'R' : L'-') << ((s.flags & 2) ? L'W' : L'-')
            << ((s.flags & 1) ? L'X' : L'-') << L" ELF_VA=0x" << std::hex << s.virtualAddress
            << L" file_offset=0x" << s.offset << L" filesz=0x" << s.fileSize << L" memsz=0x" << s.memorySize
            << std::dec << L"\n";
    }
}
std::wstring WideAscii(const std::string& value) { return {value.begin(), value.end()}; }
std::optional<std::string> NumberAscii(const std::wstring& value) {
    std::string result;
    for (const wchar_t c : value) {
        if (c > 127) return {};
        result.push_back(static_cast<char>(c));
    }
    return result;
}
}
int wmain(int argc, wchar_t** argv) {
    // CRT преобразует широкий вывод в UTF-8 и при перенаправлении в файл.
    _setmode(_fileno(stdout), _O_U8TEXT);
    _setmode(_fileno(stderr), _O_U8TEXT);
    try {
        if (argc < 2) { Usage(); return 2; }
        const std::wstring command = argv[1];
        if (command == L"--help") { Usage(); return 0; }
        if (command != L"identity" && command != L"scan" && command != L"probe") { Usage(); return 2; }
        std::map<std::wstring, std::wstring> arguments;
        for (int i = 2; i < argc; i += 2) {
            if (i + 1 >= argc || !std::wstring(argv[i]).starts_with(L"--") || !arguments.emplace(argv[i], argv[i + 1]).second) {
                std::wcerr << L"Неверный или повторный аргумент\n"; return 2;
            }
        }
        bs::ScanOptions scanOptions;
        std::optional<DWORD> pid;
        std::optional<std::uint64_t> offset;
        std::filesystem::path mappingPath;
        for (const auto& [key, value] : arguments) {
            if (key == L"--mapping" && command == L"probe") { mappingPath = value; continue; }
            std::uint64_t number{};
            const auto ascii = NumberAscii(value);
            if (!ascii || !bs::ParseNumber(*ascii, number)) {
                std::wcerr << L"Некорректное число: " << key << L"\n"; return 2;
            }
            if (key == L"--pid" && number && number <= (std::numeric_limits<DWORD>::max)()) pid = static_cast<DWORD>(number);
            else if (command == L"scan" && key == L"--max-bytes" && number) scanOptions.maxReadBytes = number;
            else if (command == L"scan" && key == L"--timeout-ms" && number && number <= 3600000)
                scanOptions.timeout = std::chrono::milliseconds(number);
            else if (command == L"scan" && key == L"--begin" && number) scanOptions.begin = number;
            else if (command == L"scan" && key == L"--end" && number) scanOptions.end = number;
            else if (command == L"probe" && key == L"--offset") offset = number;
            else { std::wcerr << L"Неизвестный или недопустимый параметр: " << key << L"\n"; return 2; }
        }
        if (command == L"probe" && mappingPath.empty()) { Usage(); return 2; }
        bs::MemoryError openError;
        auto memory = bs::ProcessMemory::Open(pid, openError);
        if (!memory) { PrintError(openError); return 1; }
        PrintIdentity(memory->Identity());
        if (command == L"identity") return 0;
        if (command == L"scan") {
            const auto result = bs::ScanElf(*memory, scanOptions);
            for (const auto& candidate : result.candidates) {
                std::wcout << L"\nELF candidate host_header=0x" << std::hex << candidate.hostHeader << std::dec
                    << L" guest_header=UNKNOWN\n  SONAME (file layout): "
                    << (candidate.fileSoname ? WideAscii(*candidate.fileSoname) : L"UNAVAILABLE")
                    << L"\n  SONAME (affine memory layout): "
                    << (candidate.affineSoname ? WideAscii(*candidate.affineSoname) : L"UNAVAILABLE") << L"\n";
                PrintSegments(candidate.image);
            }
            std::wcout << L"\ncandidates=" << result.candidates.size() << L" bytes_attempted=" << result.bytesAttempted
                << L" bytes_read=" << result.bytesRead << L" failed_bytes=" << result.failedBytes
                << L" next_address=0x" << std::hex << result.nextAddress << std::dec
                << L"\ncomplete=" << (result.complete ? L"yes" : L"no") << L" reason=" << WideAscii(result.stopReason) << L"\n";
            return result.complete ? 0 : 3;
        }
        std::string error;
        const auto mapping = bs::GuestMapping::Load(mappingPath, *memory, error);
        if (!mapping) { std::wcerr << WideAscii(error) << L"\n"; return 1; }
        const auto location = bs::LocateMappedModule(*memory, *mapping, error);
        if (!location) {
            std::wcerr << WideAscii(error) << L"\n";
            if (memory->LastError().code != bs::MemoryErrorCode::None) PrintError(memory->LastError());
            return 1;
        }
        std::wcout << L"libil2cpp.so: host_header=0x" << std::hex << location->hostHeader
            << L" guest_header=0x" << location->guestHeader << L" guest_load_bias=0x" << location->guestLoadBias << std::dec << L"\n";
        PrintSegments(location->image);
        const auto testOffset = offset.value_or(location->image.headerVirtualAddress);
        std::uint64_t guestAddress{};
        if (!bs::ContainsLoadRange(location->image, testOffset, sizeof(std::uint32_t)) ||
            !bs::Add(location->guestLoadBias, testOffset, guestAddress)) {
            std::wcerr << L"Тестовое смещение вне PT_LOAD или вызывает переполнение\n"; return 1;
        }
        // Перевод может пересекать границу host-страниц: ReadGuest собирает полный результат.
        std::uint32_t value{};
        if (!mapping->ReadGuest(*memory, guestAddress, std::as_writable_bytes(std::span(&value, 1)), error)) {
            std::wcerr << WideAscii(error) << L"\n"; PrintError(memory->LastError()); return 1;
        }
        // Повторная проверка отсекает исчезнувший/заменённый ELF-заголовок, но не делает снимок атомарным.
        std::uint32_t magic{};
        if (!mapping->ReadGuest(*memory, location->guestHeader, std::as_writable_bytes(std::span(&magic, 1)), error) ||
            magic != 0x464c457f) {
            std::wcerr << L"ELF-заголовок изменился во время чтения\n"; return 1;
        }
        std::wcout << L"Read<uint32_t>: ELF_VA=0x" << std::hex << testOffset << L" guest_VA=0x" << guestAddress
            << L" value=0x" << value << std::dec << L"\n";
        if (const auto host = mapping->Translate(guestAddress, sizeof(value))) {
            const auto direct = memory->Read<std::uint32_t>(host->address);
            if (!direct) { PrintError(memory->LastError()); return 1; }
            std::wcout << L"Повторное host-чтение Read<uint32_t>(0x" << std::hex << host->address << L") = 0x"
                << *direct << std::dec << L" (два чтения могут видеть разные значения)\n";
        }
        return 0;
    } catch (const std::exception& exception) {
        std::wcerr << L"Ошибка: " << WideAscii(exception.what()) << L"\n";
        return 1;
    }
}
