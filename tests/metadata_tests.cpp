#include "metadata.hpp"
#include "guest_mapping.hpp"
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace bs::metadata;
namespace {
using Bytes = std::vector<std::byte>;
void Put(Bytes& b, std::size_t offset, std::uint32_t value) {
    std::memcpy(b.data()+offset, &value, 4);
}
// Независимая разметка синтетического v29 без сериализации структур парсера.
Bytes Fixture() {
    Bytes b(480);
    Put(b,0,0xFAB11BAF);
    Put(b,4,29);
    Put(b,8,256); Put(b,12,8);
    Put(b,16,264); Put(b,20,1);
    Put(b,256,1);
    Put(b,24,268); Put(b,28,24);
    constexpr char names[] = "\0Player\0Demo\0hp\0owner";
    std::memcpy(b.data()+268,names,sizeof(names));
    Put(b,96,292); Put(b,100,24);
    Put(b,292,13); Put(b,296,22); Put(b,300,0x04000001);
    Put(b,304,16); Put(b,308,7); Put(b,312,0x04000002);
    Put(b,160,316); Put(b,164,88);
    Put(b,316,1); Put(b,320,8); Put(b,324,7);
    Put(b,340,UINT32_MAX); Put(b,384,2); Put(b,400,0x02000001);
    b.resize(404);
    return b;
}
void Check(bool ok, const std::string& msg) {
    if (!ok) throw std::runtime_error(msg);
}
}

int main() try {
    auto b = Fixture();
    std::string error;
    auto read = [&](std::uint64_t off, std::span<std::byte> out) {
        Check(off <= b.size() && out.size() <= b.size()-off, "out-of-range read");
        std::memcpy(out.data(), b.data()+off, out.size());
        return true;
    };
    auto m = Parse(read,b.size(),error);
    Check(m && m->Find("Player").size()==1 && m->Find("Actor").empty() &&
          m->types[0].nameSpace=="Demo" && m->FieldsOf(0).size()==2 &&
          m->fields[0].name=="hp" && !m->fields[0].typeName && !m->fields[0].instanceOffset &&
          m->fields[1].typeName=="Demo.Player" && m->fields[1].recordOffset==304, "parse " + error);
    for (std::size_t size=0; size<b.size(); ++size)
        Check(!Parse(read,size,error) && !error.empty(), "truncation");
    auto reject = [&](std::size_t at, std::uint32_t value) {
        Put(b,at,value);
        Check(!Parse(read,b.size(),error) && !error.empty(), "accepted invalid data at "+std::to_string(at));
        b = Fixture();
    };
    for (std::size_t i=0; i<31; ++i) {
        reject(8+i*8,UINT32_MAX);
        reject(12+i*8,INT32_MAX);
    }
    reject(0,0); reject(4,31); reject(96,268); reject(100,23); reject(256,2);
    reject(316,24); reject(316,UINT32_MAX); reject(296,UINT32_MAX); reject(348,INT32_MAX);
    reject(384,3); reject(269,0xff); reject(288,0x41414141);
    Check(!Parse([&](auto off,auto out){return off!=292 && read(off,out);},b.size(),error),"read failure");
    const auto path = std::filesystem::path(L"synthetic-v29.dat");
    std::ofstream(path,std::ios::binary).write(reinterpret_cast<const char*>(b.data()),b.size());
    auto file = FromFile(path,error);
    Check(file && file->fields[0].name=="hp","file " + error);
    const auto layout = "synthetic-layout.tsv";
    const auto line = "0\t0\t33554433\t67108865\t22\thp\t0\t16\tSystem.Int32\n";
    std::ofstream(layout) << line << line;
    Check(!ApplyLayout(*file,layout,error) && !file->fields[0].typeName,"duplicate/rollback");
    std::ofstream(layout) << "0\t0\t33554433\t67108865\t23\thp\t0\t16\tSystem.Int32\n";
    Check(!ApplyLayout(*file,layout,error),"mismatched type");
    std::ofstream(layout) << line;
    Check(ApplyLayout(*file,layout,error) && file->fields[0].instanceOffset==0u &&
          file->fields[0].typeName=="System.Int32","layout " + error);
    bs::MemoryError e;
    auto memory = bs::ProcessMemory::Open(GetCurrentProcessId(),e,L"metadata_tests.exe");
    Check(memory.has_value(),"open self");
    const auto& id=memory->Identity();
    constexpr std::uint64_t base=0x100000;
    bs::MappingConfig cfg{id.pid,1,id.imageSize,id.imageTimestamp,id.creationTime,base,
        "libil2cpp.so","synthetic","owned memory",{{base,reinterpret_cast<std::uintptr_t>(b.data()),b.size()}}};
    auto map=bs::GuestMapping::Create(cfg,*memory,error);
    Check(map.has_value(),"mapping " + error);
    auto guest=FromGuest(*memory,*map,base,b.size(),error);
    Check(guest && guest->fields[1].name=="owner","guest " + error);
    Check(!FromGuest(*memory,*map,base,b.size()+1,error) &&
          !FromGuest(*memory,*map,UINT64_MAX,b.size(),error),"guest bounds");
    std::cout << "PASS metadata v29\n";
    return 0;
} catch(const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
