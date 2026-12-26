#include "metadata.hpp"
#include <Windows.h>
#include <charconv>
#include <fstream>
#include <map>
#include <stdexcept>
#include <utility>

namespace bs::metadata {
// Дополнительный экспорт собственной сборки. Его происхождение проверяет вызывающий.
bool ApplyLayout(Metadata& m, const std::filesystem::path& path, std::string& error) try {
    error.clear();
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() <= 0 || input.tellg() > 16*1024*1024)
        throw std::runtime_error("Missing or oversized layout");
    input.seekg(0);
    struct Entry {
        std::string type;
        std::optional<std::uint32_t> offset;
    };
    std::map<std::size_t, Entry> pending;
    std::string line;
    std::size_t row = 0;
    while (std::getline(input, line)) {
        ++row;
        if (line.ends_with('\r')) line.pop_back();
        std::string_view rest(line);
        auto fail = [&]() { throw std::runtime_error("Invalid layout row " + std::to_string(row)); };
        auto next = [&]() {
            const auto tab = rest.find('\t');
            if (tab == rest.npos || !tab) fail();
            const auto part = rest.substr(0, tab);
            rest.remove_prefix(tab + 1);
            return part;
        };
        auto number = [&](std::string_view part) {
            unsigned value{};
            const auto last = part.data() + part.size();
            auto [p, ec] = std::from_chars(part.data(), last, value);
            if (ec != std::errc{} || p != last) fail();
            return value;
        };
        const auto owner = number(next());
        const auto index = number(next());
        if (owner >= m.types.size() || index >= m.fields.size()) fail();
        const auto& t = m.types[owner].def;
        const auto& f = m.fields[index];
        if (!t.fieldCount || index - static_cast<unsigned>(t.fieldStart) >= t.fieldCount ||
            number(next()) != t.token || number(next()) != f.def.token ||
            number(next()) != static_cast<unsigned>(f.def.typeIndex) || next() != f.name) fail();
        const auto off = next();
        const auto size = number(next());
        if (rest.empty() || rest.size() > 65535 || rest.find_first_of("\t\r\0", 0, 3) != rest.npos ||
            !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, rest.data(), static_cast<int>(rest.size()), nullptr, 0) ||
            (f.typeName && *f.typeName != rest) || f.instanceOffset) fail();
        Entry entry{std::string(rest), {}};
        if (off != "-") {
            entry.offset = number(off);
            if (*entry.offset >= size || size > INT32_MAX) fail();
        } else if (size) fail();
        if (!pending.emplace(index, std::move(entry)).second) fail();
    }
    if (!input.eof() || input.bad() || pending.empty()) throw std::runtime_error("Incomplete layout");
    for (auto& [i, entry] : pending) {
        m.fields[i].typeName = std::move(entry.type);
        m.fields[i].instanceOffset = entry.offset;
    }
    return true;
} catch (const std::exception& e) {
    error = e.what();
    return false;
}
}
