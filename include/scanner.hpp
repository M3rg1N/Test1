#pragma once
#include "elf.hpp"
#include "process_memory.hpp"
#include <chrono>
#include <vector>

namespace bs {
struct ElfCandidate {
    std::uintptr_t hostHeader{};
    // Сканирование host-памяти не устанавливает guest VA.
    std::optional<std::uint64_t> guestHeader;
    ElfImage image;
    std::optional<std::string> fileSoname;
    std::optional<std::string> affineSoname;
};
struct ScanOptions {
    std::uintptr_t begin{}, end{};
    std::uint64_t maxReadBytes{8ull * 1024 * 1024 * 1024};
    std::chrono::milliseconds timeout{30000};
    std::size_t maxCandidates{1024};
};
struct ScanResult {
    std::vector<ElfCandidate> candidates;
    std::uint64_t bytesAttempted{}, bytesRead{}, failedBytes{};
    std::uintptr_t nextAddress{};
    bool complete{};
    std::string stopReason;
};
ScanResult ScanElf(ProcessMemory&, const ScanOptions& = {});
}
