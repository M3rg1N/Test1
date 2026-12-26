#include "scanner.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <span>

namespace bs {
ScanResult ScanElf(ProcessMemory& memory, const ScanOptions& options) {
    ScanResult result;
    SYSTEM_INFO system{};
    GetNativeSystemInfo(&system);
    const auto minimum = reinterpret_cast<std::uintptr_t>(system.lpMinimumApplicationAddress);
    const auto maximum = reinterpret_cast<std::uintptr_t>(system.lpMaximumApplicationAddress) + 1;
    auto cursor = options.begin ? options.begin : minimum;
    const auto end = options.end ? options.end : maximum;
    result.nextAddress = cursor;
    if (cursor < minimum || cursor >= end || end > maximum || !options.maxReadBytes ||
        options.timeout.count() <= 0 || !options.maxCandidates || options.maxCandidates > 4096) {
        result.stopReason = "Invalid scan bounds/budgets";
        return result;
    }
    const auto deadline = std::chrono::steady_clock::now() + options.timeout;
    std::vector<std::byte> buffer(1024 * 1024 + 3);
    std::array<std::byte, 3> tail{};
    std::size_t tailSize{};
    std::uintptr_t expectedNext{};
    auto stopped = [&](bool includeReadBudget = true) {
        if (std::chrono::steady_clock::now() >= deadline) result.stopReason = "Time budget reached";
        else if (includeReadBudget && result.bytesAttempted >= options.maxReadBytes) result.stopReason = "Read budget reached";
        else if (result.candidates.size() >= options.maxCandidates) result.stopReason = "Candidate limit reached";
        else if (!memory.Alive()) result.stopReason = "Process exited or query failed";
        return !result.stopReason.empty();
    };
    auto consume = [&](std::uintptr_t address, std::size_t size) {
        const auto prefix = expectedNext == address ? tailSize : 0;
        std::copy_n(tail.begin(), prefix, buffer.begin());
        auto bytes = std::span(buffer).subspan(prefix, size);
        result.bytesAttempted += size;
        if (!memory.ReadBytes(address, bytes)) return false;
        result.bytesRead += size;
        const auto base = address - prefix;
        const auto total = prefix + size;
        for (std::size_t i = 0; i + 4 <= total; ++i) {
            if (buffer[i] != std::byte{0x7f} || buffer[i + 1] != std::byte{'E'} ||
                buffer[i + 2] != std::byte{'L'} || buffer[i + 3] != std::byte{'F'}) continue;
            if (stopped(false)) break;
            const auto header = base + i;
            std::string parseError;
            // Дополнительные чтения метаданных ограничены 1 MiB на кандидата.
            std::uint64_t metadataBytes{};
            ReadBytes relative = [&](std::uint64_t offset, std::span<std::byte> out) {
                std::uint64_t host{};
                if (!Add(header, offset, host) || out.size() > 1024 * 1024 - metadataBytes ||
                    std::chrono::steady_clock::now() >= deadline) return false;
                metadataBytes += out.size();
                return memory.ReadBytes(host, out);
            };
            auto image = ParseElf(relative, parseError);
            if (!image) continue;
            ElfCandidate candidate;
            candidate.hostHeader = header;
            candidate.image = std::move(*image);
            // Два способа адресации дают только свидетельство об имени, а не доказательство загрузки.
            ReadBytes fileVirtual = [&](std::uint64_t va, std::span<std::byte> out) {
                for (const auto& s : candidate.image.segments) {
                    if (s.type != 1 || va < s.virtualAddress || out.size() > s.fileSize ||
                        va - s.virtualAddress > s.fileSize - out.size()) continue;
                    return relative(s.offset + (va - s.virtualAddress), out);
                }
                return false;
            };
            candidate.fileSoname = ReadSoname(candidate.image, fileVirtual);
            ReadBytes affineVirtual = [&](std::uint64_t va, std::span<std::byte> out) {
                if (va < candidate.image.headerVirtualAddress || !ContainsLoadRange(candidate.image, va, out.size())) return false;
                return relative(va - candidate.image.headerVirtualAddress, out);
            };
            candidate.affineSoname = ReadSoname(candidate.image, affineVirtual);
            result.candidates.push_back(std::move(candidate));
        }
        tailSize = (std::min)(std::size_t{3}, total);
        std::copy_n(buffer.begin() + static_cast<std::ptrdiff_t>(total - tailSize), tailSize, tail.begin());
        expectedNext = address + size;
        return true;
    };
    while (cursor < end) {
        result.nextAddress = cursor;
        if (stopped()) return result;
        MEMORY_BASIC_INFORMATION information{};
        if (!memory.Query(cursor, information)) { result.stopReason = "VirtualQueryEx failed"; return result; }
        const auto base = reinterpret_cast<std::uintptr_t>(information.BaseAddress);
        std::uint64_t regionEnd{};
        if (!Add(base, information.RegionSize, regionEnd) || regionEnd <= cursor) {
            result.stopReason = "Invalid memory region"; return result;
        }
        const auto limit = (std::min)(end, static_cast<std::uintptr_t>(regionEnd));
        if (!ProcessMemory::Readable(information)) { cursor = limit; tailSize = 0; continue; }
        while (cursor < limit) {
            result.nextAddress = cursor;
            if (stopped()) return result;
            const auto size = static_cast<std::size_t>((std::min)({std::uint64_t{1024 * 1024},
                std::uint64_t(limit - cursor), options.maxReadBytes - result.bytesAttempted}));
            if (consume(cursor, size)) {
                cursor += size;
                if (!result.stopReason.empty()) return result;
                continue;
            }
            // Страницы могли измениться после VirtualQueryEx: повторяем меньшими порциями.
            tailSize = 0;
            const auto failedEnd = cursor + size;
            while (cursor < failedEnd) {
                result.nextAddress = cursor;
                if (stopped()) return result;
                const auto pageRemaining = system.dwPageSize - cursor % system.dwPageSize;
                const auto part = static_cast<std::size_t>((std::min)({std::uint64_t(pageRemaining),
                    std::uint64_t(failedEnd - cursor), options.maxReadBytes - result.bytesAttempted}));
                if (!consume(cursor, part)) { result.failedBytes += part; tailSize = 0; }
                if (!result.stopReason.empty()) return result;
                cursor += part;
            }
        }
    }
    result.nextAddress = cursor;
    result.complete = result.failedBytes == 0;
    result.stopReason = result.complete ? "All readable regions in scope scanned" : "Read failures left gaps";
    return result;
}
}
