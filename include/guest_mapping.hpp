#pragma once
#include "elf.hpp"
#include "process_memory.hpp"
#include <filesystem>
#include <vector>

namespace bs {
bool ParseNumber(const std::string& text, std::uint64_t& value);
struct MappingRange {
    // Все диапазоны полуоткрытые: [начало, начало + размер).
    std::uint64_t guestVirtual{};
    std::uintptr_t hostVirtual{};
    std::uint64_t size{};
};
struct MappingConfig {
    DWORD hostPid{}, guestPid{}, hostImageSize{}, hostImageTimestamp{};
    std::uint64_t hostCreation{}, guestHeader{};
    std::string module, emulatorBuild, source;
    std::vector<MappingRange> ranges;
};
struct HostAddress {
    std::uintptr_t address{};
    std::uint64_t available{};
};
class GuestMapping {
public:
    static std::optional<GuestMapping> Load(const std::filesystem::path&, const ProcessMemory&, std::string& error);
    static std::optional<GuestMapping> Create(MappingConfig, const ProcessMemory&, std::string& error);
    std::optional<HostAddress> Translate(std::uint64_t guestAddress, std::uint64_t size = 1) const;
    bool ReadGuest(ProcessMemory&, std::uint64_t guestAddress, std::span<std::byte>, std::string& error) const;
    bool Covers(std::uint64_t guestAddress, std::uint64_t size) const;
    const MappingConfig& Config() const { return config_; }
private:
    MappingConfig config_;
};
struct ModuleLocation {
    std::uintptr_t hostHeader{};
    std::uint64_t guestHeader{}, guestLoadBias{};
    ElfImage image;
};
// Ищем библиотеку в подтверждённой извне таблице, не предполагая линейную guest RAM.
std::optional<ModuleLocation> LocateMappedModule(ProcessMemory&, const GuestMapping&, std::string& error);
}
