#include "metadata.hpp"
#include "guest_mapping.hpp"
#include <algorithm>
#include <cstring>
#include <map>
#include <stdexcept>
#include <utility>

namespace bs::metadata {
namespace {
constexpr std::array<int, SectionCount> stride{
    8, 1, 1, 24, 20, 32, 12, 12, 1, 12, 12, 12, 16, 4, 16, 4, 4, 4, 8, 88, 40, 64, 8, 4, 1, 8, 4, 8, 8, 1, 4
};
void Require(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

template<class T>
std::vector<T> Load(const ReadBytes& read, Section s) {
    const auto length = static_cast<std::size_t>(s.size);
    Require(length % sizeof(T) == 0, "Invalid record size");
    std::vector<T> result(length / sizeof(T));
    auto bytes = std::as_writable_bytes(std::span(result));
    for (std::size_t i = 0; i < length;) {
        const auto n = std::min(length - i, std::size_t{1048576});
        Require(read(static_cast<std::uint64_t>(s.offset) + i, bytes.subspan(i, n)), "Section read failed");
        i += n;
    }
    return result;
}
}

std::optional<Metadata> Parse(const ReadBytes& read, std::uint64_t size, std::string& error) try {
    error.clear();
    Metadata m{};
    auto& h = m.header;
    auto bytes = std::as_writable_bytes(std::span(&h, 1));
    Require(read && size >= 8 && read(0, bytes.first(8)), "Cannot read metadata prefix");
    Require(h.magic == 0xFAB11BAFu, "Bad metadata magic");
    Require(h.version == 29, "Unsupported metadata version " + std::to_string(h.version));
    Require(size >= sizeof(Header) && read(8, bytes.subspan(8)), "Truncated v29 header");
    const auto& s = h.sections;
    Require(s[StringLiteral].offset == sizeof(Header), "Unexpected v29 header size");
    for (std::size_t i = 0; i < SectionCount; ++i) {
        const auto [off, len] = s[i];
        const auto start = static_cast<std::uint64_t>(off);
        const auto detail = "Invalid section #" + std::to_string(i);
        Require(off >= 0 && len >= 0 && start <= size && static_cast<std::uint64_t>(len) <= size - start
            && len % stride[i] == 0, detail);
        if (!len) continue;
        Require(start >= sizeof(Header), detail);
        for (std::size_t j = 0; j < i; ++j) {
            const auto prior = static_cast<std::uint64_t>(s[j].offset);
            Require(!s[j].size || prior + s[j].size <= start || start + len <= prior, detail + " overlaps");
        }
    }
    auto count = [&](SectionId id) { return s[id].size / stride[id]; };
    auto range = [&](SectionId id, int first, int n) {
        return (first == -1 && !n) || (first >= 0 && first <= count(id) && n <= count(id) - first);
    };
    Require(count(TypeDefinitions) > 0 && count(Strings) > 0, "Missing types or strings");
    Require(count(TypeDefinitions) <= 1000000 && count(Fields) <= 3000000 &&
        count(StringLiteral) <= 4000000 && count(Strings) <= 128*1024*1024, "Metadata resource limit");
    for (const auto& l : Load<Literal>(read, s[StringLiteral])) {
        Require(l.dataIndex >= 0 && l.dataIndex <= s[StringLiteralData].size &&
            l.length <= static_cast<unsigned>(s[StringLiteralData].size - l.dataIndex), "Invalid literal range");
    }
    const auto strings = Load<char>(read, s[Strings]);
    std::size_t budget = 128*1024*1024;
    auto name = [&](int index, bool allowEmpty = false) {
        Require(index >= 0 && index < s[Strings].size, "Invalid string index");
        const auto p = strings.data() + index;
        const auto end = static_cast<const char*>(std::memchr(p, 0,
            std::min<std::size_t>(strings.size() - index, 65536)));
        Require(end && (allowEmpty || end != p), "Empty, oversized or unterminated name");
        const auto n = static_cast<std::size_t>(end - p);
        Require(n <= budget, "Expanded name limit");
        budget -= n;
        Require(!n || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, static_cast<int>(n), nullptr, 0),
                "Invalid UTF-8 name");
        return std::string(p, n);
    };
    std::map<int, std::size_t> byValue;
    std::vector<bool> owned(count(Fields));
    m.types.reserve(count(TypeDefinitions));
    for (const auto& t : Load<TypeDef>(read, s[TypeDefinitions])) {
        Require(t.byvalTypeIndex >= 0 && t.parentIndex >= -1 && t.elementTypeIndex >= -1 &&
            t.declaringTypeIndex >= -1 && (t.genericContainerIndex == -1 ||
            range(GenericContainers, t.genericContainerIndex, 1)), "Invalid type reference");
        Require(range(Fields,t.fieldStart,t.fieldCount) && range(Methods,t.methodStart,t.methodCount) &&
            range(Events,t.eventStart,t.eventCount) && range(Properties,t.propertyStart,t.propertyCount) &&
            range(NestedTypes,t.nestedTypesStart,t.nestedCount) && range(Interfaces,t.interfacesStart,t.interfaceCount) &&
            range(VtableMethods,t.vtableStart,t.vtableCount) && range(InterfaceOffsets,t.interfaceOffsetsStart,t.offsetCount),
            "Invalid member range for TypeDef #" + std::to_string(m.types.size()));
        for (int j = 0; j < t.fieldCount; ++j) {
            Require(!owned[t.fieldStart+j], "Multiple owners for field");
            owned[t.fieldStart+j] = true;
        }
        Require(byValue.emplace(t.byvalTypeIndex, m.types.size()).second, "Duplicate byvalTypeIndex");
        m.types.push_back({t, name(t.nameIndex), name(t.namespaceIndex, true)});
    }
    m.fields.reserve(count(Fields));
    for (const auto& f : Load<FieldDef>(read, s[Fields])) {
        Require(owned[m.fields.size()] && f.typeIndex >= 0, "Unowned field or invalid type index");
        Field field{f, name(f.nameIndex), s[Fields].offset + m.fields.size()*sizeof(FieldDef), {}, {}};
        // TypeIndex и TypeDefinitionIndex принадлежат разным таблицам.
        if (const auto it = byValue.find(f.typeIndex); it != byValue.end()) {
            const auto& t = m.types[it->second];
            const auto length = t.nameSpace.size() + t.name.size() + 1;
            Require(length <= budget, "Expanded type name limit");
            budget -= length;
            field.typeName = t.nameSpace.empty() ? t.name : t.nameSpace + "." + t.name;
        }
        m.fields.push_back(std::move(field));
    }
    return m;
} catch (const std::exception& e) {
    error = e.what();
    return {};
} catch (...) {
    error = "Read callback failed";
    return {};
}

std::vector<std::size_t> Metadata::Find(std::string_view name) const {
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < types.size(); ++i)
        if (types[i].name == name) result.push_back(i);
    return result;
}
std::span<const Field> Metadata::FieldsOf(std::size_t index) const {
    const auto& t = types.at(index).def;
    if (!t.fieldCount) return {};
    const auto start = static_cast<std::size_t>(t.fieldStart);
    if (start > fields.size() || t.fieldCount > fields.size()-start) throw std::out_of_range("field range");
    return std::span(fields).subspan(start, t.fieldCount);
}

std::optional<Metadata> FromFile(const std::filesystem::path& path, std::string& error) {
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart < 0) {
        error = "Cannot open or size metadata file";
        return {};
    }
    return Parse([&](std::uint64_t off, std::span<std::byte> out) {
        LARGE_INTEGER pos{};
        pos.QuadPart = static_cast<LONGLONG>(off);
        DWORD got{};
        return SetFilePointerEx(file.get(), pos, nullptr, FILE_BEGIN) &&
            ReadFile(file.get(), out.data(), static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size();
    }, static_cast<std::uint64_t>(size.QuadPart), error);
}

std::optional<Metadata> FromGuest(ProcessMemory& memory, const GuestMapping& map, std::uint64_t base,
                                  std::uint64_t size, std::string& error) {
    std::uint64_t end{};
    if (!base || !size || !Add(base, size, end) || !map.Covers(base, size)) {
        error = "Metadata guest range missing or overflowing";
        return {};
    }
    std::string detail;
    auto result = Parse([&](std::uint64_t off, std::span<std::byte> out) {
        return off <= size && out.size() <= size - off && map.ReadGuest(memory, base + off, out, detail);
    }, size, error);
    if (!result && !detail.empty()) error += ": " + detail;
    return result;
}
}
