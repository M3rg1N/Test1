#include "elf.hpp"
#include <algorithm>
#include <array>
#include <limits>

namespace bs {
bool Add(std::uint64_t a, std::uint64_t b, std::uint64_t& result) {
    if (b > (std::numeric_limits<std::uint64_t>::max)() - a) return false;
    result = a + b;
    return true;
}
namespace {
// Поля декодируются побайтно: нет зависимости от упаковки структур SDK или aliasing.
std::uint64_t Le(std::span<const std::byte> bytes, std::size_t offset, std::size_t size) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i)
        value |= std::uint64_t(std::to_integer<unsigned char>(bytes[offset + i])) << (8 * i);
    return value;
}
}
std::optional<ElfImage> ParseElf(const ReadBytes& read, std::string& error) {
    error.clear();
    auto fail = [&](const char* reason) -> std::optional<ElfImage> { error = reason; return {}; };
    std::array<std::byte, 64> header{};
    // Сначала читаем e_ident, чтобы выбрать точный размер ELF32 или ELF64.
    if (!read(0, std::span(header).first(16))) return fail("ELF identification is unreadable");
    if (Le(header, 0, 4) != 0x464c457f) return fail("Invalid ELF magic");
    const auto elfClass = Le(header, 4, 1);
    if ((elfClass != 1 && elfClass != 2) || Le(header, 5, 1) != 1 || Le(header, 6, 1) != 1)
        return fail("Only little-endian ELF32/ELF64 version 1 is supported");
    ElfImage image;
    image.is64 = elfClass == 2;
    const std::size_t headerSize = image.is64 ? 64 : 52;
    if (!read(0, std::span(header).first(headerSize))) return fail("ELF header is unreadable");
    image.type = static_cast<std::uint16_t>(Le(header, 16, 2));
    image.machine = static_cast<std::uint16_t>(Le(header, 18, 2));
    if ((image.type != 2 && image.type != 3) || image.machine == 0 || Le(header, 20, 4) != 1)
        return fail("Not an executable/shared ELF version 1");
    if (Le(header, image.is64 ? 52 : 40, 2) != headerSize) return fail("Invalid e_ehsize");
    image.programOffset = Le(header, image.is64 ? 32 : 28, image.is64 ? 8 : 4);
    image.programEntrySize = static_cast<std::uint16_t>(Le(header, image.is64 ? 54 : 42, 2));
    image.programCount = static_cast<std::uint16_t>(Le(header, image.is64 ? 56 : 44, 2));
    const std::size_t entrySize = image.is64 ? 56 : 32;
    // PN_XNUM и необычные таблицы отклоняются явно; случайные данные не становятся адресами.
    if (image.programEntrySize != entrySize || image.programCount == 0 || image.programCount > 1024 ||
        image.programOffset < headerSize || image.programOffset > 16 * 1024 * 1024)
        return fail("Unsupported or invalid program header table");
    std::uint64_t tableEnd{};
    if (!Add(image.programOffset, std::uint64_t(image.programCount) * entrySize, tableEnd))
        return fail("Program header table overflow");
    std::optional<std::uint64_t> headerVirtual;
    bool tableCovered = false;
    std::optional<std::uint64_t> previousLoadEnd;
    for (std::uint16_t i = 0; i < image.programCount; ++i) {
        std::array<std::byte, 56> ph{};
        if (!read(image.programOffset + std::uint64_t(i) * entrySize, std::span(ph).first(entrySize)))
            return fail("Program header is unreadable");
        Segment s;
        s.type = static_cast<std::uint32_t>(Le(ph, 0, 4));
        s.flags = static_cast<std::uint32_t>(Le(ph, image.is64 ? 4 : 24, 4));
        s.offset = Le(ph, image.is64 ? 8 : 4, image.is64 ? 8 : 4);
        s.virtualAddress = Le(ph, image.is64 ? 16 : 8, image.is64 ? 8 : 4);
        s.fileSize = Le(ph, image.is64 ? 32 : 16, image.is64 ? 8 : 4);
        s.memorySize = Le(ph, image.is64 ? 40 : 20, image.is64 ? 8 : 4);
        s.alignment = Le(ph, image.is64 ? 48 : 28, image.is64 ? 8 : 4);
        std::uint64_t fileEnd{}, memoryEnd{};
        if (!Add(s.offset, s.fileSize, fileEnd) || !Add(s.virtualAddress, s.memorySize, memoryEnd))
            return fail("Segment range overflow");
        if (s.type == 1) {
            // Сегменты проверяются до использования адресов для чтения динамической таблицы.
            if (s.fileSize > s.memorySize || (s.flags & ~7u) != 0)
                return fail("Invalid PT_LOAD sizes/flags");
            if (s.alignment > 1 && ((s.alignment & (s.alignment - 1)) != 0 ||
                s.offset % s.alignment != s.virtualAddress % s.alignment))
                return fail("Invalid PT_LOAD alignment");
            // Перекрывающиеся байтовые PT_LOAD здесь не поддерживаются; общая граничная страница допустима.
            if (previousLoadEnd && s.virtualAddress < *previousLoadEnd)
                return fail("Overlapping or unsorted PT_LOAD ranges are unsupported");
            previousLoadEnd = memoryEnd;
            if (s.offset == 0 && s.fileSize >= headerSize) {
                if (headerVirtual) return fail("Ambiguous ELF header mapping");
                headerVirtual = s.virtualAddress;
            }
            if (s.offset <= image.programOffset && fileEnd >= tableEnd) {
                // Таблица должна быть в том же линейном участке ELF, что и заголовок.
                if (headerVirtual && s.virtualAddress >= s.offset &&
                    s.virtualAddress - s.offset == *headerVirtual) tableCovered = true;
            }
        }
        image.segments.push_back(s);
    }
    if (!headerVirtual || !tableCovered) return fail("No supported PT_LOAD mapping for ELF header/phdrs");
    image.headerVirtualAddress = *headerVirtual;
    return image;
}
bool ContainsLoadRange(const ElfImage& image, std::uint64_t address, std::uint64_t size) {
    if (!size) return false;
    for (const auto& s : image.segments)
        if (s.type == 1 && address >= s.virtualAddress && size <= s.memorySize &&
            address - s.virtualAddress <= s.memorySize - size) return true;
    return false;
}
std::optional<std::string> ReadSoname(const ElfImage& image, const ReadBytes& read) {
    const Segment* dynamic = nullptr;
    for (const auto& s : image.segments) if (s.type == 2) {
        if (dynamic) return {};
        dynamic = &s;
    }
    const std::uint64_t entrySize = image.is64 ? 16u : 8u;
    if (!dynamic || dynamic->fileSize % entrySize != 0 || dynamic->fileSize > 1024 * 1024 ||
        !ContainsLoadRange(image, dynamic->virtualAddress, dynamic->fileSize)) return {};
    std::optional<std::uint64_t> strtab, strsz, name;
    // DT_SONAME содержит индекс строки; DT_STRTAB и DT_STRSZ ограничивают её адрес и длину.
    bool terminated = false;
    for (std::uint64_t offset = 0; offset < dynamic->fileSize; offset += entrySize) {
        std::array<std::byte, 16> entry{};
        if (!read(dynamic->virtualAddress + offset, std::span(entry).first(static_cast<std::size_t>(entrySize)))) return {};
        const auto tag = Le(entry, 0, image.is64 ? 8 : 4);
        const auto value = Le(entry, image.is64 ? 8 : 4, image.is64 ? 8 : 4);
        if (tag == 0) { terminated = true; break; }
        auto assign = [value](std::optional<std::uint64_t>& field) { if (field) return false; field = value; return true; };
        if ((tag == 5 && !assign(strtab)) || (tag == 10 && !assign(strsz)) || (tag == 14 && !assign(name))) return {};
    }
    if (!terminated || !strtab || !strsz || !name || *name >= *strsz || *strsz > 64 * 1024 * 1024 ||
        !ContainsLoadRange(image, *strtab, *strsz)) return {};
    std::string result;
    const auto limit = (std::min)(*strsz - *name, std::uint64_t{4096});
    for (std::uint64_t i = 0; i < limit; ++i) {
        std::byte b{};
        if (!read(*strtab + *name + i, std::span(&b, 1))) return {};
        const auto c = std::to_integer<unsigned char>(b);
        if (c == 0) return result.empty() ? std::nullopt : std::optional(result);
        if (c < 32 || c > 126) return {};
        result.push_back(static_cast<char>(c));
    }
    return {};
}
}
