#include "guest_mapping.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <system_error>

namespace bs {
bool ParseNumber(const std::string& text, std::uint64_t& value) {
    if (text.empty()) return false;
    const bool hex = text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
    const auto* begin = text.data() + (hex ? 2 : 0);
    const auto result = std::from_chars(begin, text.data() + text.size(), value, hex ? 16 : 10);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}
std::optional<GuestMapping> GuestMapping::Load(const std::filesystem::path& path,
    const ProcessMemory& memory, std::string& error) {
    error.clear();
    std::error_code fileError;
    const auto bytes = std::filesystem::file_size(path, fileError);
    if (fileError || bytes > 1024 * 1024) { error = "Mapping file missing or larger than 1 MiB"; return {}; }
    std::ifstream input(path);
    if (!input) { error = "Cannot open mapping file"; return {}; }
    MappingConfig config;
    std::set<std::string> seen;
    std::string line;
    std::size_t lineNumber{};
    auto fail = [&](const char* reason) -> std::optional<GuestMapping> {
        error = "Mapping line " + std::to_string(lineNumber) + ": " + reason; return {};
    };
    while (std::getline(input, line)) {
        if (++lineNumber > 4096 || line.size() > 8192) return fail("Input limit exceeded");
        std::istringstream row(line);
        std::string key;
        if (!(row >> key) || key.starts_with('#')) continue;
        if (key == "range") {
            if (config.ranges.size() >= 1024) return fail("Too many ranges");
            std::string guest, host, size, extra;
            MappingRange range;
            std::uint64_t hostValue{};
            if (!(row >> guest >> host >> size) || (row >> extra) ||
                !ParseNumber(guest, range.guestVirtual) || !ParseNumber(host, hostValue) || !ParseNumber(size, range.size))
                return fail("Expected range <guest VA> <host VA> <size>");
            range.hostVirtual = hostValue;
            config.ranges.push_back(range);
            continue;
        }
        if (!seen.insert(key).second) return fail("Duplicate key");
        if (key == "source" || key == "emulator_build") {
            std::string text;
            std::getline(row >> std::ws, text);
            if (!text.empty() && text.back() == '\r') text.pop_back();
            if (text.empty()) return fail("Empty provenance/build");
            (key == "source" ? config.source : config.emulatorBuild) = text;
            continue;
        }
        std::string text, extra;
        if (!(row >> text) || (row >> extra)) return fail("Expected one value");
        if (key == "module") { config.module = text; continue; }
        std::uint64_t value{};
        if (!ParseNumber(text, value)) return fail("Invalid unsigned number");
        if (key == "format") { if (value != 1) return fail("Unsupported format version"); }
        else if (key == "host_creation") config.hostCreation = value;
        else if (key == "guest_header") config.guestHeader = value;
        else {
            if (value > (std::numeric_limits<DWORD>::max)()) return fail("DWORD overflow");
            const auto number = static_cast<DWORD>(value);
            if (key == "host_pid") config.hostPid = number;
            else if (key == "guest_pid") config.guestPid = number;
            else if (key == "host_image_size") config.hostImageSize = number;
            else if (key == "host_image_timestamp") config.hostImageTimestamp = number;
            else return fail("Unknown key");
        }
    }
    if (!input.eof()) return fail("File read failed");
    if (seen.size() != 10 || !seen.contains("format")) return fail("Missing required keys (see README)");
    return Create(std::move(config), memory, error);
}
std::optional<GuestMapping> GuestMapping::Create(MappingConfig config, const ProcessMemory& memory, std::string& error) {
    error.clear();
    const auto& id = memory.Identity();
    if (config.hostPid != id.pid || config.hostCreation != id.creationTime ||
        config.hostImageSize != id.imageSize || config.hostImageTimestamp != id.imageTimestamp) {
        error = "Mapping belongs to a different host process session/build"; return {};
    }
    if (!config.guestPid || !config.guestHeader || config.module != "libil2cpp.so" ||
        config.emulatorBuild.empty() || config.source.empty() || config.ranges.empty() || config.ranges.size() > 1024) {
        error = "Missing guest identity, module, build, provenance or ranges"; return {};
    }
    SYSTEM_INFO system{};
    GetNativeSystemInfo(&system);
    const auto maximum = reinterpret_cast<std::uintptr_t>(system.lpMaximumApplicationAddress);
    std::sort(config.ranges.begin(), config.ranges.end(), [](const auto& a, const auto& b) { return a.guestVirtual < b.guestVirtual; });
    std::uint64_t previousEnd{};
    for (const auto& range : config.ranges) {
        std::uint64_t guestEnd{}, hostEnd{};
        if (!range.size || !range.hostVirtual || !Add(range.guestVirtual, range.size, guestEnd) ||
            !Add(range.hostVirtual, range.size, hostEnd) || hostEnd - 1 > maximum || range.guestVirtual < previousEnd) {
            error = "Invalid/overlapping guest range or host address overflow"; return {};
        }
        previousEnd = guestEnd;
    }
    // Один host-байт не должен заявляться как два разных guest-байта этой библиотеки.
    auto byHost = config.ranges;
    std::sort(byHost.begin(), byHost.end(), [](const auto& a, const auto& b) { return a.hostVirtual < b.hostVirtual; });
    for (std::size_t i = 1; i < byHost.size(); ++i)
        if (byHost[i].hostVirtual < byHost[i - 1].hostVirtual + byHost[i - 1].size) {
            error = "Overlapping host ranges are unsupported"; return {};
        }
    GuestMapping result;
    result.config_ = std::move(config);
    if (!result.Covers(result.config_.guestHeader, 16)) { error = "ELF header is outside supplied ranges"; return {}; }
    return result;
}
std::optional<HostAddress> GuestMapping::Translate(std::uint64_t guest, std::uint64_t size) const {
    if (!size) return {};
    const auto it = std::upper_bound(config_.ranges.begin(), config_.ranges.end(), guest,
        [](std::uint64_t address, const MappingRange& range) { return address < range.guestVirtual; });
    if (it == config_.ranges.begin()) return {};
    const auto& range = *std::prev(it);
    const auto offset = guest - range.guestVirtual;
    if (offset >= range.size || size > range.size - offset) return {};
    return HostAddress{range.hostVirtual + offset, range.size - offset};
}
bool GuestMapping::Covers(std::uint64_t address, std::uint64_t size) const {
    std::uint64_t end{};
    if (!size || !Add(address, size, end)) return false;
    while (address < end) {
        const auto host = Translate(address);
        if (!host) return false;
        address += (std::min)(end - address, host->available);
    }
    return true;
}
bool GuestMapping::ReadGuest(ProcessMemory& memory, std::uint64_t guest, std::span<std::byte> out, std::string& error) const {
    error.clear();
    const auto& id = memory.Identity();
    if (id.pid != config_.hostPid || id.creationTime != config_.hostCreation || !memory.Alive()) {
        error = "Host process session is no longer valid"; return false;
    }
    if (!Covers(guest, out.size())) { error = "Guest address is not covered by supplied mapping"; return false; }
    // Временный буфер исключает публикацию частичного результата при разрыве host-диапазонов.
    if (out.size() > 16 * 1024 * 1024) { error = "Guest read exceeds 16 MiB limit"; return false; }
    std::vector<std::byte> temporary(out.size());
    for (std::size_t copied = 0; copied < out.size();) {
        const auto host = Translate(guest + copied);
        if (!host) { error = "Mapping gap"; return false; }
        const auto count = static_cast<std::size_t>((std::min)(std::uint64_t(out.size() - copied), host->available));
        if (!memory.ReadBytes(host->address, std::span(temporary).subspan(copied, count))) {
            error = "Host memory read failed; inspect ProcessMemory::LastError"; return false;
        }
        copied += count;
    }
    std::copy(temporary.begin(), temporary.end(), out.begin());
    return true;
}
std::optional<ModuleLocation> LocateMappedModule(ProcessMemory& memory, const GuestMapping& mapping, std::string& error) {
    error.clear();
    const auto guestHeader = mapping.Config().guestHeader;
    ReadBytes relative = [&](std::uint64_t offset, std::span<std::byte> bytes) {
        std::uint64_t address{};
        return Add(guestHeader, offset, address) && mapping.ReadGuest(memory, address, bytes, error);
    };
    auto image = ParseElf(relative, error);
    if (!image) return {};
    if (image->type != 3 || guestHeader < image->headerVirtualAddress) {
        error = "Expected ET_DYN with a nonnegative guest load bias"; return {};
    }
    const auto bias = guestHeader - image->headerVirtualAddress;
    for (const auto& segment : image->segments) if (segment.type == 1 && segment.memorySize) {
        std::uint64_t address{};
        if (!Add(bias, segment.virtualAddress, address) || !mapping.Covers(address, segment.memorySize)) {
            error = "Supplied mapping does not cover every PT_LOAD segment"; return {};
        }
    }
    ReadBytes virtualRead = [&](std::uint64_t va, std::span<std::byte> bytes) {
        std::uint64_t address{};
        return Add(bias, va, address) && mapping.ReadGuest(memory, address, bytes, error);
    };
    const auto soname = ReadSoname(*image, virtualRead);
    if (!soname || *soname != mapping.Config().module) {
        error = "DT_SONAME unavailable/mismatched; module identity was not established"; return {};
    }
    const auto host = mapping.Translate(guestHeader, 4);
    if (!host) { error = "ELF magic is split across host ranges; no contiguous host header address"; return {}; }
    error.clear();
    return ModuleLocation{host->address, guestHeader, bias, std::move(*image)};
}
}
