#include "metadata.hpp"
#include <Windows.h>
#include <iostream>

int wmain(int argc, wchar_t** argv) {
    if (argc < 2 || argc > 4) {
        std::cerr << "Usage: bs_metadata global-metadata.dat [Player|*] [layout.tsv]\n";
        return 2;
    }
    std::string error;
    auto m = bs::metadata::FromFile(argv[1], error);
    if (!m || (argc == 4 && !bs::metadata::ApplyLayout(*m, argv[3], error))) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto query = argc >= 3 ? argv[2] : L"Player";
    const auto n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, query, -1, nullptr, 0, nullptr, nullptr);
    if (!n) return 2;
    std::string key(n, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, query, -1, key.data(), n, nullptr, nullptr)) return 2;
    key.pop_back();
    std::cout << "metadata v" << m->header.version << " types=" << m->types.size()
              << " fields=" << m->fields.size() << '\n';
    bool found = false;
    for (std::size_t i = 0; i < m->types.size(); ++i) {
        const auto& t = m->types[i];
        if (key != "*" && key != t.name) continue;
        found = true;
        std::cout << "#" << i << " " << (t.nameSpace.empty() ? "" : t.nameSpace + ".")
                  << t.name << " token=" << t.def.token << '\n';
        auto index = t.def.fieldStart;
        for (const auto& f : m->FieldsOf(i)) {
            std::cout << "  #" << index++ << " " << f.name << " type=" << f.typeName.value_or("unknown")
                      << " typeIndex=" << f.def.typeIndex << " token=" << f.def.token
                      << " record_file_offset=0x" << std::hex << f.recordOffset << " instance_offset=";
            if (f.instanceOffset) std::cout << "0x" << *f.instanceOffset;
            else std::cout << "unknown";
            std::cout << std::dec << '\n';
        }
    }
    if (!found) std::cerr << "Type not found\n";
    return found ? 0 : 3;
}
