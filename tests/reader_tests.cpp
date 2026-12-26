#include "guest_mapping.hpp"
#include "scanner.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
unsigned checks{};
void Check(bool condition, const char* text) {
    ++checks;
    if (!condition) throw std::runtime_error(text);
}
void Put(std::vector<std::byte>& data, std::size_t offset, std::uint64_t value, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) data.at(offset + i) = std::byte((value >> (8 * i)) & 0xff);
}
std::vector<std::byte> Fixture(bool is64) {
    std::vector<std::byte> data(0x3000);
    Put(data, 0, 0x464c457f, 4); Put(data, 4, is64 ? 2 : 1, 1);
    Put(data, 5, 1, 1); Put(data, 6, 1, 1); Put(data, 16, 3, 2);
    Put(data, 18, is64 ? 62 : 3, 2); Put(data, 20, 1, 4);
    if (is64) {
        Put(data, 32, 64, 8); Put(data, 52, 64, 2); Put(data, 54, 56, 2); Put(data, 56, 3, 2);
        const auto ph = [&](std::size_t i, std::uint64_t type, std::uint64_t flags, std::uint64_t off,
                            std::uint64_t va, std::uint64_t file, std::uint64_t mem, std::uint64_t align) {
            const auto p = 64 + i * 56;
            Put(data, p, type, 4); Put(data, p + 4, flags, 4); Put(data, p + 8, off, 8);
            Put(data, p + 16, va, 8); Put(data, p + 32, file, 8); Put(data, p + 40, mem, 8); Put(data, p + 48, align, 8);
        };
        ph(0, 1, 5, 0, 0, 0x800, 0x1000, 0x1000);
        ph(1, 1, 6, 0x1000, 0x2000, 0x400, 0x1000, 0x1000);
        ph(2, 2, 6, 0x1100, 0x2100, 64, 64, 8);
        Put(data, 0x1100, 5, 8); Put(data, 0x1108, 0x2200, 8);
        Put(data, 0x1110, 10, 8); Put(data, 0x1118, 64, 8);
        Put(data, 0x1120, 14, 8); Put(data, 0x1128, 1, 8);
        std::memcpy(data.data() + 0x1201, "libil2cpp.so", 12);
        Put(data, 0x1300, 0x1234abcd, 4);
    } else {
        Put(data, 28, 52, 4); Put(data, 40, 52, 2); Put(data, 42, 32, 2); Put(data, 44, 2, 2);
        Put(data, 52, 1, 4); Put(data, 52 + 16, 0x1000, 4); Put(data, 52 + 20, 0x1000, 4);
        Put(data, 52 + 24, 7, 4); Put(data, 52 + 28, 0x1000, 4);
        Put(data, 84, 2, 4); Put(data, 88, 0x200, 4); Put(data, 92, 0x200, 4);
        Put(data, 100, 32, 4); Put(data, 104, 32, 4); Put(data, 108, 6, 4); Put(data, 112, 4, 4);
        Put(data, 0x200, 5, 4); Put(data, 0x204, 0x300, 4);
        Put(data, 0x208, 10, 4); Put(data, 0x20c, 32, 4);
        Put(data, 0x210, 14, 4); Put(data, 0x214, 1, 4);
        std::memcpy(data.data() + 0x301, "libil2cpp.so", 12);
    }
    return data;
}
bs::ReadBytes BufferReader(const std::vector<std::byte>& data) {
    return [&data](std::uint64_t address, std::span<std::byte> out) {
        if (address > data.size() || out.size() > data.size() - address) return false;
        std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(address), out.size(), out.begin());
        return true;
    };
}
struct Allocation {
    explicit Allocation(std::size_t length) : data(static_cast<std::byte*>(VirtualAlloc(nullptr, length, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))) {
        if (!data) throw std::runtime_error("VirtualAlloc failed");
    }
    ~Allocation() { VirtualFree(data, 0, MEM_RELEASE); }
    Allocation(const Allocation&) = delete;
    Allocation& operator=(const Allocation&) = delete;
    std::uintptr_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }
    std::byte* data;
};
bs::MappingConfig Config(const bs::ProcessMemory& memory) {
    const auto& id = memory.Identity();
    bs::MappingConfig config;
    config.hostPid = id.pid; config.hostCreation = id.creationTime;
    config.hostImageSize = id.imageSize; config.hostImageTimestamp = id.imageTimestamp;
    config.guestPid = 1; config.guestHeader = 0x700000000000;
    config.module = "libil2cpp.so"; config.emulatorBuild = "SYNTHETIC TEST; not BlueStacks";
    config.source = "Owned test buffers with a synthetic guest address space";
    return config;
}
void TestElf() {
    std::string error;
    for (const bool is64 : {false, true}) {
        auto file = Fixture(is64);
        const auto image = bs::ParseElf(BufferReader(file), error);
        Check(image.has_value() && error.empty(), "valid ELF parse");
        Check(image->is64 == is64, "ELF class");
        bs::ReadBytes fileVirtual = [&](std::uint64_t va, std::span<std::byte> out) {
            for (const auto& s : image->segments) {
                if (s.type != 1 || va < s.virtualAddress || out.size() > s.fileSize || va - s.virtualAddress > s.fileSize - out.size()) continue;
                return BufferReader(file)(s.offset + va - s.virtualAddress, out);
            }
            return false;
        };
        Check(bs::ReadSoname(*image, fileVirtual) == "libil2cpp.so", "SONAME in ELF32/ELF64 file layout");
        Check(bs::ContainsLoadRange(*image, 0, 4), "PT_LOAD contains magic");
        Check(!bs::ContainsLoadRange(*image, 0x1000, 4), "PT_LOAD boundary/gap excluded");
        Check(!bs::ContainsLoadRange(*image, UINT64_MAX - 2, 4), "PT_LOAD overflow excluded");
        file[5] = std::byte{2};
        Check(!bs::ParseElf(BufferReader(file), error), "big endian rejected");
        file = Fixture(is64); file.resize(20);
        Check(!bs::ParseElf(BufferReader(file), error), "truncated header rejected");
    }
    auto file = Fixture(true);
    Put(file, 64 + 32, 0x1001, 8);
    Check(!bs::ParseElf(BufferReader(file), error), "filesz greater than memsz rejected");
    file = Fixture(true); Put(file, 56, 65535, 2);
    Check(!bs::ParseElf(BufferReader(file), error), "extended phnum explicitly rejected");
    file = Fixture(true); Put(file, 64 + 56 + 16, UINT64_MAX - 1, 8);
    Check(!bs::ParseElf(BufferReader(file), error), "segment overflow rejected");
    file = Fixture(true); Put(file, 64 + 48, 3, 8);
    Check(!bs::ParseElf(BufferReader(file), error), "non power-of-two alignment rejected");
    std::uint64_t number{};
    Check(bs::ParseNumber("0x1234", number) && number == 0x1234, "hex parser");
    Check(bs::ParseNumber("0", number) && number == 0, "zero distinct from missing value");
    for (const auto* invalid : {"-1", "+1", "0x", "12x", "18446744073709551616"})
        Check(!bs::ParseNumber(invalid, number), "invalid number rejected");
}
void TestReader(bs::ProcessMemory& memory) {
    std::uint32_t value = 0xabcdef12;
    Check(memory.Read<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&value)) == value, "Read<T> valid");
    Check(!memory.Read<std::uint32_t>(0), "null rejected");
    Check(memory.LastError().code == bs::MemoryErrorCode::InvalidAddress, "invalid address category");
    Check(!memory.Read<std::uint64_t>(UINTPTR_MAX - 1), "host range overflow rejected");
    SYSTEM_INFO system{}; GetNativeSystemInfo(&system);
    Allocation allocation(std::size_t(system.dwPageSize) * 2);
    DWORD old{};
    Check(VirtualProtect(allocation.data + system.dwPageSize, system.dwPageSize, PAGE_NOACCESS, &old) != FALSE, "set inaccessible test page");
    Check(!memory.Read<std::uint64_t>(allocation.Address() + system.dwPageSize - 4), "cross inaccessible page rejected");
    bs::MemoryError error;
    Check(!bs::ProcessMemory::Open(GetCurrentProcessId(), error, L"HD-Player.exe"), "wrong target image rejected");
    Check(error.code == bs::MemoryErrorCode::InvalidProcess, "wrong image category");
    Check(!bs::ProcessMemory::Open({}, error, L"__bs_reader_nonexistent_process__.exe"), "process not found");
    Check(error.code == bs::MemoryErrorCode::ProcessNotFound, "not found category");
    Check(!bs::ProcessMemory::Open(DWORD{0}, error), "zero PID rejected");
}
void TestScanner(bs::ProcessMemory& memory) {
    constexpr std::size_t length = 2 * 1024 * 1024;
    Allocation allocation(length);
    const auto file = Fixture(true);
    // ELF magic пересекает границу двух блоков по 1 MiB.
    const auto offset = 1024 * 1024 - 2;
    std::copy(file.begin(), file.end(), allocation.data + offset);
    bs::ScanOptions options;
    options.begin = allocation.Address(); options.end = allocation.Address() + length;
    options.maxReadBytes = length;
    const auto result = bs::ScanElf(memory, options);
    Check(result.complete, "bounded scan completed at exact byte budget");
    Check(result.bytesRead == length && result.failedBytes == 0, "scan byte counters");
    Check(result.candidates.size() == 1, "one cross-block ELF candidate");
    Check(result.candidates[0].hostHeader == allocation.Address() + offset, "scanner host address");
    Check(!result.candidates[0].guestHeader, "scanner does not invent guest address");
    Check(result.candidates[0].fileSoname == "libil2cpp.so", "file SONAME found");
    Check(!result.candidates[0].affineSoname, "file copy not mislabelled affine runtime layout");
    options.maxReadBytes = 512;
    Check(!bs::ScanElf(memory, options).complete, "read budget stops scan explicitly");
}
void TestMapping(bs::ProcessMemory& memory) {
    Allocation header(0x1000), data(0x1000);
    const auto file = Fixture(true);
    std::copy_n(file.begin(), 0x800, header.data);
    std::copy_n(file.begin() + 0x1000, 0x400, data.data);
    auto config = Config(memory);
    const auto guest = config.guestHeader;
    config.ranges = {{guest, header.Address(), 0x1000}, {guest + 0x2000, data.Address(), 0x1000}};
    std::string error;
    auto mapping = bs::GuestMapping::Create(config, memory, error);
    Check(mapping.has_value(), "valid non-linear mapping");
    Check(mapping->Translate(guest + 0x2300, 4)->address == data.Address() + 0x300, "guest to host translation");
    Check(!mapping->Translate(guest + 0x1000), "mapping gap rejected");
    Check(!mapping->Translate(guest + 0xfff, 2), "noncontiguous span not returned as one host address");
    Check(!mapping->Covers(UINT64_MAX - 1, 4), "guest span overflow rejected");
    auto module = bs::LocateMappedModule(memory, *mapping, error);
    Check(module.has_value(), "mapped module validated by SONAME");
    Check(module->guestLoadBias == guest && module->hostHeader == header.Address(), "module addresses");
    std::uint32_t result{};
    Check(mapping->ReadGuest(memory, guest + 0x2300, std::as_writable_bytes(std::span(&result, 1)), error) && result == 0x1234abcd,
        "read synthetic value at ELF virtual offset");
    config.hostCreation++;
    Check(!bs::GuestMapping::Create(config, memory, error), "stale host session rejected");
    config.hostCreation--;
    config.ranges.push_back({guest + 1, data.Address(), 2});
    Check(!bs::GuestMapping::Create(config, memory, error), "overlapping guest mapping rejected");
    config.ranges.pop_back();
    config.ranges[1].hostVirtual = header.Address();
    Check(!bs::GuestMapping::Create(config, memory, error), "overlapping host mapping rejected");
    config.ranges[1].hostVirtual = data.Address();

    // Тот же перевод должен работать при смежных guest-диапазонах и несмежных host-буферах.
    config.ranges[1].guestVirtual = guest + 0x1000;
    mapping = bs::GuestMapping::Create(config, memory, error);
    Check(mapping.has_value(), "adjacent guest ranges accepted");
    header.data[0xffe] = std::byte{0x11}; header.data[0xfff] = std::byte{0x22};
    data.data[0] = std::byte{0x33}; data.data[1] = std::byte{0x44};
    Check(mapping->ReadGuest(memory, guest + 0xffe, std::as_writable_bytes(std::span(&result, 1)), error) && result == 0x44332211,
        "guest read crosses disjoint host buffers");
    result = 0xdeadbeef;
    DWORD old{};
    Check(VirtualProtect(data.data, 0x1000, PAGE_NOACCESS, &old) != FALSE, "protect mapped test page");
    Check(!mapping->ReadGuest(memory, guest + 0xffe, std::as_writable_bytes(std::span(&result, 1)), error) && result == 0xdeadbeef,
        "failed guest read leaves caller buffer unchanged");
    Check(VirtualProtect(data.data, 0x1000, PAGE_READWRITE, &old) != FALSE, "restore mapped test page");

    struct TempFile {
        std::filesystem::path path;
        ~TempFile() { DeleteFileW(path.c_str()); }
    } temp{std::filesystem::temp_directory_path() / (L"bs_reader_test_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()) + L".map.txt")};
    auto writeConfig = [&]() {
        std::ofstream out(temp.path);
        out << "format 1\nhost_pid " << config.hostPid << "\nhost_creation " << config.hostCreation
            << "\nhost_image_size " << config.hostImageSize << "\nhost_image_timestamp " << config.hostImageTimestamp
            << "\nguest_pid " << config.guestPid << "\nguest_header " << config.guestHeader << "\nmodule " << config.module
            << "\nemulator_build " << config.emulatorBuild << "\nsource " << config.source << '\n';
        for (const auto& range : config.ranges) out << "range " << range.guestVirtual << ' ' << range.hostVirtual << ' ' << range.size << '\n';
    };
    writeConfig();
    Check(bs::GuestMapping::Load(temp.path, memory, error).has_value(), "mapping file roundtrip");
    { std::ofstream append(temp.path, std::ios::app); append << "host_pid 1\n"; }
    Check(!bs::GuestMapping::Load(temp.path, memory, error), "duplicate config key rejected");
    writeConfig();
    { std::ofstream append(temp.path, std::ios::app); append << "unknown 1\n"; }
    Check(!bs::GuestMapping::Load(temp.path, memory, error), "unknown config key rejected");
}
void TestExitedProcess() {
    std::array<wchar_t, 32768> path{};
    Check(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())) != 0, "get test executable path");
    const auto eventName = L"Local\\bs_reader_exit_test_" + std::to_wstring(GetCurrentProcessId());
    const auto readyName = eventName + L"_ready";
    bs::UniqueHandle event(CreateEventW(nullptr, TRUE, FALSE, eventName.c_str()));
    bs::UniqueHandle ready(CreateEventW(nullptr, TRUE, FALSE, readyName.c_str()));
    Check(bool(event), "create child exit event");
    Check(bool(ready), "create child ready event");
    auto command = L"\"" + std::wstring(path.data()) + L"\" --wait-event " + eventName + L" " + readyName;
    STARTUPINFOW startup{}; startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    Check(CreateProcessW(path.data(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, nullptr, &startup, &process) != FALSE, "start owned child process");
    bs::UniqueHandle child(process.hProcess), thread(process.hThread);
    // CreateProcess возвращает до инициализации загрузчика; ждём входа дочернего процесса в main.
    Check(WaitForSingleObject(ready.get(), 10000) == WAIT_OBJECT_0, "child loader initialized");
    bs::MemoryError error;
    auto memory = bs::ProcessMemory::Open(process.dwProcessId, error, L"reader_tests.exe");
    SetEvent(event.get());
    Check(WaitForSingleObject(child.get(), 10000) == WAIT_OBJECT_0, "child exited");
    Check(memory.has_value(), "opened child before exit");
    Check(!memory->Read<std::uint32_t>(memory->Identity().imageBase), "read after exit rejected");
    Check(memory->LastError().code == bs::MemoryErrorCode::ProcessExited, "process exit category");
}
}
int wmain(int argc, wchar_t** argv) {
    if (argc == 4 && std::wstring(argv[1]) == L"--wait-event") {
        bs::UniqueHandle event(OpenEventW(SYNCHRONIZE, FALSE, argv[2]));
        bs::UniqueHandle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, argv[3]));
        if (!event || !ready || !SetEvent(ready.get())) return 1;
        return event && WaitForSingleObject(event.get(), 10000) == WAIT_OBJECT_0 ? 0 : 1;
    }
    try {
        TestElf();
        bs::MemoryError error;
        auto memory = bs::ProcessMemory::Open(GetCurrentProcessId(), error, L"reader_tests.exe");
        Check(memory.has_value(), "open test process with read/query rights");
        TestReader(*memory); TestScanner(*memory); TestMapping(*memory); TestExitedProcess();
        std::cout << "PASS: " << checks << " checks\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "FAIL after " << checks << " checks: " << exception.what() << '\n';
        return 1;
    }
}
