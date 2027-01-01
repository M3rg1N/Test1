#include <jni.h>
#include <link.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>

namespace {
constexpr size_t kMarkerSize = 16;
constexpr size_t kMaxPageSize = 65536;
constexpr size_t kMarkerOffset = 32;
alignas(kMaxPageSize) volatile uint8_t markers[2 * kMaxPageSize];
size_t pageSize = 0;

using Marker = std::array<uint8_t, kMarkerSize>;

struct LoadRange {
    uintptr_t begin;
    uintptr_t end;
};

struct LoadedProbe {
    uintptr_t addresses[2];
    uintptr_t bias = 0;
    std::array<LoadRange, 128> loads{};
    size_t loadCount = 0;
    std::string name;
};

bool ContainsMarker(const LoadRange& range, uintptr_t address) {
    return address >= range.begin && address < range.end && kMarkerSize <= range.end - address;
}

int FindLoadedProbe(dl_phdr_info* info, size_t, void* context) {
    auto& probe = *static_cast<LoadedProbe*>(context);
    const std::string_view name = info->dlpi_name ? info->dlpi_name : "";
    if (name != "libprobe.so" && !name.ends_with("/libprobe.so")) {
        return 0;
    }

    const uintptr_t bias = info->dlpi_addr;
    size_t count = 0;
    bool contains[2]{};
    for (size_t i = 0; i < info->dlpi_phnum; ++i) {
        const auto& phdr = info->dlpi_phdr[i];
        if (phdr.p_type != PT_LOAD) {
            continue;
        }
        if (count == probe.loads.size() || phdr.p_vaddr > UINTPTR_MAX - bias) {
            return 0;
        }
        const uintptr_t begin = bias + phdr.p_vaddr;
        if (phdr.p_memsz > UINTPTR_MAX - begin) {
            return 0;
        }
        const LoadRange range{begin, begin + phdr.p_memsz};
        probe.loads[count++] = range;
        for (size_t marker = 0; marker < 2; ++marker) {
            contains[marker] |= ContainsMarker(range, probe.addresses[marker]);
        }
    }

    if (!contains[0] || !contains[1] || name.find_first_of("\r\n") != name.npos) {
        return 0;
    }
    probe.name = name;
    probe.bias = bias;
    probe.loadCount = count;
    return 1;
}

void WriteHexBytes(std::ostream& out, const Marker& bytes) {
    out << std::hex << std::setfill('0');
    for (uint8_t byte : bytes) {
        out << std::setw(2) << static_cast<unsigned>(byte);
    }
    out << std::dec << std::setfill(' ');
}
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_skeed_vmmprobe_ProbeActivity_buildReport(JNIEnv* env, jclass) try {
    const long detectedPageSize = sysconf(_SC_PAGESIZE);
    if (detectedPageSize < 4096 || detectedPageSize > static_cast<long>(kMaxPageSize) ||
        (detectedPageSize & (detectedPageSize - 1)) != 0) {
        return nullptr;
    }
    pageSize = static_cast<size_t>(detectedPageSize);

    Marker run{};
    FILE* random = std::fopen("/dev/urandom", "rb");
    if (!random) {
        return nullptr;
    }
    const size_t count = std::fread(run.data(), 1, run.size(), random);
    std::fclose(random);
    if (count != run.size()) {
        return nullptr;
    }

    std::array<Marker, 2> observed{};
    LoadedProbe probe{};
    for (size_t sample = 0; sample < observed.size(); ++sample) {
        const size_t offset = kMarkerOffset + sample * pageSize;
        probe.addresses[sample] = reinterpret_cast<uintptr_t>(markers + offset);
        for (size_t byte = 0; byte < kMarkerSize; ++byte) {
            markers[offset + byte] = static_cast<uint8_t>(run[byte] ^ (sample == 0 ? 0x00 : 0xFF));
        }
        for (size_t byte = 0; byte < kMarkerSize; ++byte) {
            observed[sample][byte] = markers[offset + byte];
        }
    }
    if (dl_iterate_phdr(FindLoadedProbe, &probe) != 1) {
        return nullptr;
    }

    std::ostringstream report;
    report << "PROBE 1\npid " << getpid() << "\nrun ";
    WriteHexBytes(report, run);
    report << "\nname " << probe.name << "\nbias " << std::hex << probe.bias
           << "\npage " << std::dec << pageSize << '\n';
    for (size_t i = 0; i < probe.loadCount; ++i) {
        report << std::hex << "load " << probe.loads[i].begin << ' ' << probe.loads[i].end << '\n';
    }
    for (size_t i = 0; i < observed.size(); ++i) {
        report << std::hex << "sample " << probe.addresses[i] << ' ';
        WriteHexBytes(report, observed[i]);
        report << '\n';
    }
    report << "END\n";
    return env->NewStringUTF(report.str().c_str());
} catch (...) {
    return nullptr;
}

extern "C" JNIEXPORT void JNICALL
Java_dev_skeed_vmmprobe_ProbeActivity_touchMarkers(JNIEnv*, jclass) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
    do {
        for (size_t i = 0; i < 128; ++i) {
            static_cast<void>(markers[kMarkerOffset]);
            static_cast<void>(markers[kMarkerOffset + pageSize]);
        }
    } while (std::chrono::steady_clock::now() < deadline);
}
