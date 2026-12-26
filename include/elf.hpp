#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace bs {
// Адреса ELF остаются 64-битными даже при разборе ELF32.
using ReadBytes = std::function<bool(std::uint64_t, std::span<std::byte>)>;
struct Segment {
    std::uint32_t type{}, flags{};
    std::uint64_t offset{}, virtualAddress{}, fileSize{}, memorySize{}, alignment{};
};
struct ElfImage {
    bool is64{};
    std::uint16_t type{}, machine{};
    std::uint64_t programOffset{};
    std::uint16_t programEntrySize{}, programCount{};
    std::uint64_t headerVirtualAddress{};
    std::vector<Segment> segments;
};
// Чтение заголовка и таблицы phdr относительно адреса ELF magic.
std::optional<ElfImage> ParseElf(const ReadBytes& relativeRead, std::string& error);
// Чтение PT_DYNAMIC и DT_STRTAB по виртуальным адресам ELF, до добавления load bias.
std::optional<std::string> ReadSoname(const ElfImage&, const ReadBytes& virtualRead);
bool ContainsLoadRange(const ElfImage&, std::uint64_t address, std::uint64_t size);
bool Add(std::uint64_t a, std::uint64_t b, std::uint64_t& result);
}
