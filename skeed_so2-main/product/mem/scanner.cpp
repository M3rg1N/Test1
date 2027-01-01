#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "scanner.h"
#include "memory.h"
#include "console.h"
#include <Windows.h>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "Version.lib")

namespace Scanner
{
	static mem::Memory* s_memory = nullptr;

	static constexpr size_t kMaxProbeReportSize = 16384;

	template<typename T>
	static bool ParseNumber(std::string_view text, T& out, int radix)
	{
		const auto result = std::from_chars(text.data(), text.data() + text.size(), out, radix);
		return result.ec == std::errc{} && result.ptr == text.data() + text.size();
	}

	static bool ParseMarkerBytes(std::string_view text, std::array<uint8_t, mem::kTestMarkerSize>& out)
	{
		if (text.size() != out.size() * 2)
			return false;
		for (size_t i = 0; i < out.size(); ++i)
			if (!ParseNumber(text.substr(i * 2, 2), out[i], 16))
				return false;
		return true;
	}

	static bool ReadProbeLine(std::istream& input, std::string& line)
	{
		if (!std::getline(input, line))
			return false;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		return true;
	}

	static bool ReadProbeField(std::istream& input, std::string_view prefix, std::string& value)
	{
		if (!ReadProbeLine(input, value) || !value.starts_with(prefix))
			return false;
		value.erase(0, prefix.size());
		return !value.empty();
	}

	bool ParseTestModuleReport(std::string_view text, TestModuleReport& out)
	{
		if (text.empty() || text.size() > kMaxProbeReportSize || text.find('\0') != text.npos)
			return false;

		TestModuleReport report;
		std::istringstream input{std::string(text)};
		std::string line;
		if (!ReadProbeLine(input, line) || line != "PROBE 1" ||
			!ReadProbeField(input, "pid ", line) || !ParseNumber(line, report.pid, 10) || !report.pid ||
			!ReadProbeField(input, "run ", line) || !ParseMarkerBytes(line, report.runId) ||
			!ReadProbeField(input, "name ", report.name) ||
			(report.name != "libprobe.so" && !report.name.ends_with("/libprobe.so")) ||
			!ReadProbeField(input, "bias ", line) || !ParseNumber(line, report.loadBias, 16) ||
			!ReadProbeField(input, "page ", line) || !ParseNumber(line, report.pageSize, 10) ||
			report.pageSize < 4096 || report.pageSize > 65536 ||
			(report.pageSize & (report.pageSize - 1)) != 0)
			return false;

		if (!ReadProbeLine(input, line))
			return false;
		while (line.starts_with("load "))
		{
			const std::string_view fields = std::string_view(line).substr(5);
			const auto split = fields.find(' ');
			TestLoadRange range{};
			if (report.loads.size() == 128 || split == fields.npos ||
				!ParseNumber(fields.substr(0, split), range.begin, 16) ||
				!ParseNumber(fields.substr(split + 1), range.end, 16) ||
				range.begin < report.loadBias || range.end < range.begin)
				return false;
			report.loads.push_back(range);
			if (!ReadProbeLine(input, line))
				return false;
		}

		for (size_t i = 0; i < report.markers.size(); ++i)
		{
			if (!line.starts_with("sample "))
				return false;
			auto& marker = report.markers[i];
			const std::string_view fields = std::string_view(line).substr(7);
			const auto split = fields.find(' ');
			if (split == fields.npos || !ParseNumber(fields.substr(0, split), marker.va, 16) ||
				!marker.va || (marker.va & 0xFFF) > 0x1000 - marker.bytes.size() ||
				!ParseMarkerBytes(fields.substr(split + 1), marker.bytes))
				return false;

			const bool inLoad = std::any_of(report.loads.begin(), report.loads.end(), [&](const TestLoadRange& range)
			{
				return marker.va >= range.begin && marker.va < range.end &&
					marker.bytes.size() <= range.end - marker.va;
			});
			if (!inLoad)
				return false;

			for (size_t byte = 0; byte < marker.bytes.size(); ++byte)
				if (marker.bytes[byte] != (report.runId[byte] ^ (i == 0 ? 0x00 : 0xFF)))
					return false;
			if (!ReadProbeLine(input, line))
				return false;
		}

		if (line != "END" || input.peek() != std::char_traits<char>::eof() ||
			report.markers[0].va / report.pageSize == report.markers[1].va / report.pageSize)
			return false;
		out = std::move(report);
		return true;
	}

	TestProbeResult CompareTestTranslation(const TestModuleReport& expected,
		const mem::TestTranslationSample& observed)
	{
		const auto marker = std::find_if(expected.markers.begin(), expected.markers.end(), [&](const TestMarker& item)
		{
			return item.va == observed.va && item.bytes.size() == observed.size;
		});
		if (marker == expected.markers.end() || !observed.cr3Before ||
			observed.cr3Before != observed.cr3After || observed.convertStatus != 0 ||
			!observed.vmmGpa || observed.vmmRead.status != 0 || !observed.vmmRead.bytes)
			return TestProbeResult::Inconclusive;
		if (*observed.vmmRead.bytes != marker->bytes)
			return TestProbeResult::Mismatch;
		if (observed.context.detectMode &&
			(!observed.context.mode || observed.registersBefore != observed.registersAfter))
			return TestProbeResult::Inconclusive;
		if (!observed.context.mode)
			return TestProbeResult::VmmOnlyMatch;
		if (!observed.walkGpa || observed.walkRead.status != 0 || !observed.walkRead.bytes)
			return TestProbeResult::Inconclusive;
		return observed.walkGpa == observed.vmmGpa && *observed.walkRead.bytes == marker->bytes
			? TestProbeResult::Match : TestProbeResult::Mismatch;
	}

	static void WriteVmmVersion(std::ostream& out)
	{
		const HMODULE vmm = GetModuleHandleW(L"BstkVMM.dll");
		wchar_t path[32768];
		const DWORD count = vmm ? GetModuleFileNameW(vmm, path, static_cast<DWORD>(std::size(path))) : 0;
		if (!count || count >= std::size(path))
		{
			out << "vmm_version=-\n";
			return;
		}
		DWORD unused = 0;
		const DWORD size = GetFileVersionInfoSizeW(path, &unused);
		std::vector<char> data(size);
		void* versionData = nullptr;
		UINT versionSize = 0;
		out << "vmm_version=";
		if (size && GetFileVersionInfoW(path, 0, size, data.data()) &&
			VerQueryValueW(data.data(), L"\\", &versionData, &versionSize) &&
			versionSize >= sizeof(VS_FIXEDFILEINFO))
		{
			const auto& version = *static_cast<const VS_FIXEDFILEINFO*>(versionData);
			out << HIWORD(version.dwFileVersionMS) << '.' << LOWORD(version.dwFileVersionMS) << '.'
				<< HIWORD(version.dwFileVersionLS) << '.' << LOWORD(version.dwFileVersionLS);
		}
		else
			out << '-';
		out << '\n';
	}

	template<typename T>
	static void WriteProbeValue(std::ostream& out, const std::optional<T>& value)
	{
		if (value)
			out << *value;
		else
			out << '-';
	}

	static void WriteProbeBytes(std::ostream& out, const std::array<uint8_t, mem::kTestMarkerSize>& bytes)
	{
		out << std::hex << std::setfill('0');
		for (uint8_t byte : bytes)
			out << std::setw(2) << static_cast<unsigned>(byte);
		out << std::dec << std::setfill(' ');
	}

	static void WritePhysicalRead(std::ostream& out, const mem::TestPhysicalRead& read)
	{
		WriteProbeValue(out, read.status);
		out << " bytes=";
		if (read.bytes)
			WriteProbeBytes(out, *read.bytes);
		else
			out << '-';
	}

	static void WritePagingRegisters(std::ostream& out, const mem::TestPagingRegisters& registers)
	{
		out << std::hex << " cr0=";
		WriteProbeValue(out, registers.cr0);
		out << " cr4=";
		WriteProbeValue(out, registers.cr4);
		out << " efer=";
		WriteProbeValue(out, registers.efer);
		out << std::dec;
	}

	static const char* TestResultName(TestProbeResult result)
	{
		switch (result)
		{
		case TestProbeResult::Match: return "match";
		case TestProbeResult::VmmOnlyMatch: return "vmm_only_match";
		case TestProbeResult::Mismatch: return "mismatch";
		default: return "inconclusive";
		}
	}

	static void WriteProbeSample(std::ostream& out, const mem::TestTranslationSample& sample, TestProbeResult result)
	{
		out << std::hex << "va=" << sample.va << " cr3_before=";
		WriteProbeValue(out, sample.cr3Before);
		out << " cr3_after=";
		WriteProbeValue(out, sample.cr3After);
		out << std::dec << " convert_rc=";
		WriteProbeValue(out, sample.convertStatus);
		out << std::hex << " vmm_gpa=";
		WriteProbeValue(out, sample.vmmGpa);
		out << " walk_gpa=";
		WriteProbeValue(out, sample.walkGpa);
		out << std::dec << " vmm_read_rc=";
		WritePhysicalRead(out, sample.vmmRead);
		out << " walk_read_rc=";
		WritePhysicalRead(out, sample.walkRead);
		out << " result=" << TestResultName(result) << '\n';
		if (sample.context.detectMode)
		{
			out << "  detected_mode=";
			if (sample.context.mode)
				out << static_cast<int>(*sample.context.mode);
			else
				out << '-';
			out << "\n  before";
			WritePagingRegisters(out, sample.registersBefore);
			out << "\n  after";
			WritePagingRegisters(out, sample.registersAfter);
			out << '\n';
		}
		for (size_t i = 0; i < sample.entryCount; ++i)
		{
			const auto& entry = sample.entries[i];
			out << "  entry=" << i << " width=" << entry.width << std::hex
				<< " gpa=" << entry.gpa << " value=";
			WriteProbeValue(out, entry.value);
			out << std::dec << " rc=";
			WriteProbeValue(out, entry.status);
			out << '\n';
		}
	}

	bool RunTestProbeIfRequested(HMODULE module, mem::Memory& memory)
	{
		wchar_t path[32768];
		const DWORD count = module ? GetModuleFileNameW(module, path, static_cast<DWORD>(std::size(path))) : 0;
		if (!count || count >= std::size(path))
			return false;
		const auto directory = std::filesystem::path(path).parent_path();
		const auto requestPath = directory / L"probe-request.txt";
		std::ifstream input(requestPath, std::ios::binary);
		if (!input)
		{
			if (GetFileAttributesW(requestPath.c_str()) == INVALID_FILE_ATTRIBUTES &&
				GetLastError() == ERROR_FILE_NOT_FOUND)
				return false;
			Console::LogDiagnostic("Probe: cannot read probe-request.txt");
			return true;
		}

		std::ofstream out(directory / L"probe-result.txt", std::ios::trunc);
		if (!out)
		{
			Console::LogDiagnostic("Probe: cannot open probe-result.txt");
			return true;
		}
		out << "PROBE VMM 1\n";
		WriteVmmVersion(out);

		std::array<char, kMaxProbeReportSize + 128> buffer{};
		input.read(buffer.data(), buffer.size());
		std::string_view request(buffer.data(), static_cast<size_t>(input.gcount()));
		const auto lineEnd = request.find('\n');
		if (!input.eof() || input.bad() || lineEnd == request.npos)
		{
			out << "result=invalid_request\n";
			return true;
		}
		auto header = request.substr(0, lineEnd);
		if (header.ends_with('\r'))
			header.remove_suffix(1);
		const auto split = header.find(' ');
		mem::TestPagingContext context;
		TestModuleReport report;
		const auto modeText = split == header.npos ? std::string_view{} : header.substr(split + 1);
		context.detectMode = modeText == "auto";
		unsigned mode = 0;
		if (split == header.npos || !ParseNumber(header.substr(0, split), context.vcpuId, 10) ||
			context.vcpuId < 0 || (!context.detectMode && (!ParseNumber(modeText, mode, 10) || mode > 3)) ||
			!ParseTestModuleReport(request.substr(lineEnd + 1), report))
		{
			out << "result=invalid_request\n";
			return true;
		}
		if (mode)
			context.mode = static_cast<mem::TestPagingMode>(mode);

		out << "pid=" << report.pid << " run=";
		WriteProbeBytes(out, report.runId);
		out << " vcpu=" << context.vcpuId << " requested_mode=" << modeText << '\n';
		for (const auto& marker : report.markers)
		{
			out << std::hex << "expected_va=" << marker.va << std::dec << " bytes=";
			WriteProbeBytes(out, marker.bytes);
			out << '\n';
		}

		if (!GetModuleHandleW(L"BstkVMM.dll"))
		{
			out << "result=vmm_not_loaded\n";
			return true;
		}
		if (!memory.Init())
		{
			out << "result=vmm_init_failed detail=" << memory.m_last_error << '\n';
			return true;
		}
		if (!memory.WaitCapture(3000))
		{
			out << "result=vm_capture_timeout\n";
			memory.Dispose();
			return true;
		}

		std::array<mem::TestTranslationSample, 2> selected{};
		std::array<TestProbeResult, 2> selectedResults{};
		int bestScore = -1;
		bool paired = false;
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
		do
		{
			std::array<mem::TestTranslationSample, 2> samples{};
			std::array<TestProbeResult, 2> results{};
			int score = 0;
			for (size_t i = 0; i < samples.size(); ++i)
			{
				const auto& marker = report.markers[i];
				mem::ProbeTestTranslation(memory, context, marker.va, marker.bytes.size(), samples[i]);
				results[i] = CompareTestTranslation(report, samples[i]);
				if (samples[i].convertStatus)
					score += 1;
				if (samples[i].entryCount)
					score += 2;
				if (samples[i].vmmRead.bytes == marker.bytes)
					score += 4;
				if (results[i] == TestProbeResult::Match)
					score += 8;
			}
			const auto wanted = mode || context.detectMode ? TestProbeResult::Match : TestProbeResult::VmmOnlyMatch;
			paired = results[0] == wanted && results[1] == wanted &&
				samples[0].cr3After == samples[1].cr3Before &&
				samples[0].context.mode == samples[1].context.mode &&
				samples[0].registersAfter == samples[1].registersBefore;
			if (paired || score > bestScore)
			{
				bestScore = score;
				selected = samples;
				selectedResults = results;
			}
			if (paired)
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		} while (std::chrono::steady_clock::now() < deadline);

		for (size_t i = 0; i < selected.size(); ++i)
			WriteProbeSample(out, selected[i], selectedResults[i]);
		out << "result=" << (paired ? TestResultName(selectedResults[0]) : "inconclusive") << '\n';
		out.flush();
		if (!out)
			Console::LogDiagnostic("Probe: error writing probe-result.txt");
		memory.Dispose();
		return true;
	}

	void SetMemoryInstance(mem::Memory* memory)
	{
		s_memory = memory;
	}

	template<typename T>
	static bool MemRead(size_t addr, T& out)
	{
		if (!s_memory || !s_memory->IsReadyToRead())
			return false;
		return s_memory->Read(addr, &out, sizeof(out));
	}

	static bool MemReadSpan(size_t addr, void* buf, size_t len)
	{
		if (!s_memory || !s_memory->IsReadyToRead() || !buf || len == 0)
			return false;
		return s_memory->Read(addr, buf, len);
	}

	#pragma pack(push, 1)
	struct Elf32Ehdr {
		unsigned char e_ident[16];
		uint16_t e_type;
		uint16_t e_machine;
		uint32_t e_version;
		uint32_t e_entry;
		uint32_t e_phoff;
		uint32_t e_shoff;
		uint32_t e_flags;
		uint16_t e_ehsize;
		uint16_t e_phentsize;
		uint16_t e_phnum;
		uint16_t e_shentsize;
		uint16_t e_shnum;
		uint16_t e_shstrndx;
	};
	struct Elf32Phdr {
		uint32_t p_type;
		uint32_t p_offset;
		uint32_t p_vaddr;
		uint32_t p_paddr;
		uint32_t p_filesz;
		uint32_t p_memsz;
		uint32_t p_flags;
		uint32_t p_align;
	};
	struct Elf32Dyn {
		int32_t d_tag;
		uint32_t d_val;
	};
	struct Elf64Ehdr {
		unsigned char e_ident[16];
		uint16_t e_type;
		uint16_t e_machine;
		uint32_t e_version;
		uint64_t e_entry;
		uint64_t e_phoff;
		uint64_t e_shoff;
		uint32_t e_flags;
		uint16_t e_ehsize;
		uint16_t e_phentsize;
		uint16_t e_phnum;
		uint16_t e_shentsize;
		uint16_t e_shnum;
		uint16_t e_shstrndx;
	};
	struct Elf64Phdr {
		uint32_t p_type;
		uint32_t p_flags;
		uint64_t p_offset;
		uint64_t p_vaddr;
		uint64_t p_paddr;
		uint64_t p_filesz;
		uint64_t p_memsz;
		uint64_t p_align;
	};
	struct Elf64Dyn {
		int64_t d_tag;
		uint64_t d_val;
	};
	#pragma pack(pop)

	static bool EqAsciiIgnoreCase(const char* a, const char* b)
	{
		if (!a || !b) return false;
		while (*a && *b) {
			unsigned ca = (unsigned char)*a++;
			unsigned cb = (unsigned char)*b++;
			if (ca >= 'A' && ca <= 'Z') ca += ('a' - 'A');
			if (cb >= 'A' && cb <= 'Z') cb += ('a' - 'A');
			if (ca != cb) return false;
		}
		return *a == 0 && *b == 0;
	}

	static bool ContainsAsciiIgnoreCase(const std::string& haystack, const char* needle)
	{
		if (!needle || !needle[0] || haystack.empty()) return false;
		std::string lowerHay = haystack;
		std::transform(lowerHay.begin(), lowerHay.end(), lowerHay.begin(), [](unsigned char c) {
			if (c >= 'A' && c <= 'Z') return (char)(c + ('a' - 'A'));
			return (char)c;
			});
		std::string lowerNeedle = needle;
		std::transform(lowerNeedle.begin(), lowerNeedle.end(), lowerNeedle.begin(), [](unsigned char c) {
			if (c >= 'A' && c <= 'Z') return (char)(c + ('a' - 'A'));
			return (char)c;
			});
		return lowerHay.find(lowerNeedle) != std::string::npos;
	}

	static bool IsLikelyLibUnityElf(size_t base)
	{
		constexpr uint8_t kElfClass32 = 1;
		constexpr uint8_t kElfClass64 = 2;
		constexpr uint32_t kPtDynamic = 2;
		constexpr int64_t kDtNull = 0;
		constexpr int64_t kDtStrTab = 5;
		constexpr int64_t kDtStrSz = 10;
		constexpr int64_t kDtSoName = 14;
		constexpr int kMaxPh = 128;
		constexpr int kMaxDyn = 1024;
		constexpr size_t kMaxStr = 0x8000;

		unsigned char ident[16]{};
		if (!MemReadSpan(base, ident, sizeof(ident))) return false;
		if (!(ident[0] == 0x7F && ident[1] == 'E' && ident[2] == 'L' && ident[3] == 'F')) return false;
		uint8_t cls = ident[4];

		if (cls == kElfClass32) {
			Elf32Ehdr eh{};
			if (!MemRead(base, eh)) return false;
			if (eh.e_phoff == 0 || eh.e_phentsize < sizeof(Elf32Phdr) || eh.e_phnum == 0 || eh.e_phnum > kMaxPh) return false;

			uint32_t dynVaddr = 0, dynSize = 0;
			for (uint16_t i = 0; i < eh.e_phnum; ++i) {
				Elf32Phdr ph{};
				size_t phAddr = base + (size_t)eh.e_phoff + (size_t)i * eh.e_phentsize;
				if (!MemRead(phAddr, ph)) return false;
				if (ph.p_type == kPtDynamic) { dynVaddr = ph.p_vaddr; dynSize = ph.p_memsz; break; }
			}
			if (dynVaddr == 0 || dynSize == 0) return false;

			uint32_t strTab = 0, strSz = 0, soName = 0;
			int dynLimit = (int)std::min<uint32_t>(dynSize / (uint32_t)sizeof(Elf32Dyn), kMaxDyn);
			for (int i = 0; i < dynLimit; ++i) {
				Elf32Dyn d{};
				if (!MemRead(base + (size_t)dynVaddr + (size_t)i * sizeof(Elf32Dyn), d)) return false;
				if (d.d_tag == kDtNull) break;
				if (d.d_tag == kDtStrTab) strTab = d.d_val;
				else if (d.d_tag == kDtStrSz) strSz = d.d_val;
				else if (d.d_tag == kDtSoName) soName = d.d_val;
			}
			if (!strTab || !strSz || strSz > kMaxStr) return false;
			std::vector<char> strtab((size_t)strSz + 1, 0);
			if (!MemReadSpan(base + (size_t)strTab, strtab.data(), strSz)) return false;

			if (soName < strSz) {
				const char* so = strtab.data() + soName;
				if (EqAsciiIgnoreCase(so, "libunity.so") || EqAsciiIgnoreCase(so, "libunity")) return true;
			}
			std::string all(strtab.data(), strtab.data() + strSz);
			return ContainsAsciiIgnoreCase(all, "libunity.so") || ContainsAsciiIgnoreCase(all, "libunity");
		}

		if (cls == kElfClass64) {
			Elf64Ehdr eh{};
			if (!MemRead(base, eh)) return false;
			if (eh.e_phoff == 0 || eh.e_phentsize < sizeof(Elf64Phdr) || eh.e_phnum == 0 || eh.e_phnum > kMaxPh) return false;

			uint64_t dynVaddr = 0, dynSize = 0;
			for (uint16_t i = 0; i < eh.e_phnum; ++i) {
				Elf64Phdr ph{};
				size_t phAddr = base + (size_t)eh.e_phoff + (size_t)i * eh.e_phentsize;
				if (!MemRead(phAddr, ph)) return false;
				if (ph.p_type == kPtDynamic) { dynVaddr = ph.p_vaddr; dynSize = ph.p_memsz; break; }
			}
			if (dynVaddr == 0 || dynSize == 0) return false;

			uint64_t strTab = 0, strSz = 0, soName = 0;
			int dynLimit = (int)std::min<uint64_t>(dynSize / (uint64_t)sizeof(Elf64Dyn), kMaxDyn);
			for (int i = 0; i < dynLimit; ++i) {
				Elf64Dyn d{};
				if (!MemRead(base + (size_t)dynVaddr + (size_t)i * sizeof(Elf64Dyn), d)) return false;
				if (d.d_tag == kDtNull) break;
				if (d.d_tag == kDtStrTab) strTab = d.d_val;
				else if (d.d_tag == kDtStrSz) strSz = d.d_val;
				else if (d.d_tag == kDtSoName) soName = d.d_val;
			}
			if (!strTab || !strSz || strSz > kMaxStr) return false;
			std::vector<char> strtab((size_t)strSz + 1, 0);
			if (!MemReadSpan(base + (size_t)strTab, strtab.data(), (size_t)strSz)) return false;

			if (soName < strSz) {
				const char* so = strtab.data() + (size_t)soName;
				if (EqAsciiIgnoreCase(so, "libunity.so") || EqAsciiIgnoreCase(so, "libunity")) return true;
			}
			std::string all(strtab.data(), strtab.data() + (size_t)strSz);
			return ContainsAsciiIgnoreCase(all, "libunity.so") || ContainsAsciiIgnoreCase(all, "libunity");
		}

		return false;
	}

	static constexpr size_t kPageSize = 0x1000;
	static constexpr auto kScanBudgetPerRange = std::chrono::milliseconds(8);

	static size_t FindLibUnityBaseFromGuestMemory()
	{
		struct ScanRange { size_t high; size_t low; size_t next; };
		static ScanRange ranges[] = {
			{ 0xF0000000, 0x30000000, 0xF0000000 },
			{ 0x0000007F00000000ull, 0x0000007000000000ull, 0x0000007F00000000ull }
		};
		const auto start = std::chrono::steady_clock::now();
		const uint64_t pinnedCr3 = s_memory->PinnedCr3();
		mem::TranslationStats stats{};
		size_t pages = 0, untranslatedPages = 0, readFailures = 0, elfCandidates = 0;
		size_t result = 0;
		for (auto& range : ranges) {
			const auto deadline = std::chrono::steady_clock::now() + kScanBudgetPerRange;
			do {
				const size_t addr = range.next;
				range.next = addr == range.low ? range.high : addr - kPageSize;
				size_t untranslatedAddr = 0;
				uint32_t magic = 0;
				++pages;
				if (!s_memory->Read(addr, &magic, sizeof(magic), &untranslatedAddr, &stats)) {
					if (untranslatedAddr) ++untranslatedPages;
					else ++readFailures;
					continue;
				}
				if (magic == 0x464C457F) {
					++elfCandidates;
					if (IsLikelyLibUnityElf(addr)) {
						result = addr;
						break;
					}
				}
			} while (range.next != range.high && std::chrono::steady_clock::now() < deadline);
			if (result) break;
		}
		const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - start).count();
		const size_t pagesRead = pages - untranslatedPages - readFailures;
		const char* status = "no_candidate";
		if (result) status = "found";
		else if (untranslatedPages == pages) status = "translation_failed";
		else if (!pagesRead) status = "read_failed";
		Console::LogDiagnostic("Scanner: guest probe status=%s context=%s pinned_cr3=0x%llX elapsed_ms=%lld "
			"pages=%zu pages_read=%zu untranslated=%zu read_failed=%zu elf=%zu missing_cpu=%zu "
			"convert_failed=%zu first_failure_rc=%d zero_phys=%zu result=0x%zX",
			status, pinnedCr3 ? "pinned" : "unpinned", static_cast<unsigned long long>(pinnedCr3),
			static_cast<long long>(elapsed), pages, pagesRead, untranslatedPages, readFailures, elfCandidates,
			stats.missingCpu, stats.conversionFailures, stats.firstFailureStatus, stats.zeroPhysicalAddresses, result);
		return result;
	}

	static uintptr_t LibUnityBaseFromMapsText(const std::string& maps, DWORD pid, bool& hasMapsRows)
	{
		uintptr_t base = 0;
		std::istringstream input(maps);
		for (std::string line; ReadProbeLine(input, line); ) {
			const bool mentionsLibUnity = line.find("libunity.so") != std::string::npos;
			if (hasMapsRows && !mentionsLibUnity) continue;

			std::istringstream fields(line);
			uintptr_t start = 0, finish = 0;
			uint64_t offset = 0, inode = 0;
			char dash = 0;
			std::string perms, device, path;
			if (!(fields >> std::hex >> start >> dash >> finish >> perms >> offset >> device >> std::dec >> inode)
				|| dash != '-' || !start || start >= finish)
				continue;
			hasMapsRows = true;
			if (!mentionsLibUnity || !std::getline(fields >> std::ws, path))
				continue;

			const std::string deleted = " (deleted)";
			if (path.ends_with(deleted)) path.resize(path.size() - deleted.size());
			const size_t slash = path.rfind('/');
			if (slash == std::string::npos || path.compare(slash + 1, std::string::npos, "libunity.so") != 0)
				continue;

			char prefix[64];
			snprintf(prefix, sizeof(prefix), "Scanner: guest maps pid=%lu ", pid);
			Console::LogInitLine((prefix + line + "\r\n").c_str());
			if (offset == 0 && !base)
				base = start;
		}
		return base;
	}

	static bool Win32RunCaptureWide(const std::wstring& cmdLine, std::string& out,
		DWORD waitProcessMs, DWORD* exitCode = nullptr)
	{
		out.clear();
		SECURITY_ATTRIBUTES sa{};
		sa.nLength = sizeof(sa);
		sa.bInheritHandle = TRUE;
		sa.lpSecurityDescriptor = nullptr;
		HANDLE hRead = nullptr, hWrite = nullptr;
		if (!CreatePipe(&hRead, &hWrite, &sa, 2 * 1024 * 1024))
			return false;
		SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);
		HANDLE hNul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
		STARTUPINFOW si{};
		si.cb = sizeof(si);
		si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
		si.wShowWindow = SW_HIDE;
		si.hStdOutput = hWrite;
		si.hStdError = hWrite;
		si.hStdInput = (hNul != INVALID_HANDLE_VALUE) ? hNul : GetStdHandle(STD_INPUT_HANDLE);
		PROCESS_INFORMATION pi{};
		std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
		mutableCmd.push_back(L'\0');
		BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
		CloseHandle(hWrite);
		if (hNul != INVALID_HANDLE_VALUE) CloseHandle(hNul);
		if (!ok) {
			CloseHandle(hRead);
			return false;
		}
		const ULONGLONG started = GetTickCount64();
		const auto remainingMs = [&]() -> DWORD {
			const ULONGLONG elapsed = GetTickCount64() - started;
			return elapsed < waitProcessMs ? static_cast<DWORD>(waitProcessMs - elapsed) : 0;
		};
		constexpr size_t kMaxOut = 8 * 1024 * 1024;
		char buf[16384];
		bool outputComplete = false;
		bool processExited = false;
		while (const DWORD timeLeft = remainingMs()) {
			DWORD available = 0;
			if (!PeekNamedPipe(hRead, nullptr, 0, nullptr, &available, nullptr)) {
				outputComplete = GetLastError() == ERROR_BROKEN_PIPE;
				break;
			}
			if (available) {
				if (available > kMaxOut - out.size()) break;
				DWORD read = 0;
				if (!ReadFile(hRead, buf, std::min<DWORD>(available, sizeof(buf)), &read, nullptr) || !read)
					break;
				out.append(buf, read);
			} else if (processExited) {
				outputComplete = true;
				break;
			} else {
				const DWORD wait = WaitForSingleObject(pi.hProcess, std::min<DWORD>(timeLeft, 20));
				if (wait == WAIT_FAILED) break;
				processExited = wait == WAIT_OBJECT_0;
			}
		}
		CloseHandle(hRead);
		const DWORD waitResult = WaitForSingleObject(pi.hProcess, outputComplete ? remainingMs() : 0);
		const bool capturedExit = outputComplete && waitResult == WAIT_OBJECT_0 &&
			(!exitCode || GetExitCodeProcess(pi.hProcess, exitCode));
		if (waitResult == WAIT_TIMEOUT)
			TerminateProcess(pi.hProcess, ERROR_TIMEOUT);
		CloseHandle(pi.hProcess);
		CloseHandle(pi.hThread);
		if (!capturedExit) out.clear();
		return capturedExit;
	}

	static bool RegReadStringW(HKEY root, const wchar_t* subKey, const wchar_t* valueName, std::wstring& out)
	{
		HKEY hKey = nullptr;
		if (RegOpenKeyExW(root, subKey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS)
			if (RegOpenKeyExW(root, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS)
				return false;
		wchar_t buf[512]{};
		DWORD len = sizeof(buf);
		LONG qr = RegQueryValueExW(hKey, valueName, nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &len);
		RegCloseKey(hKey);
		if (qr != ERROR_SUCCESS) return false;
		out = buf;
		return true;
	}

	static bool GetBlueStacksHdAdbPath(std::wstring& out)
	{
		// Older installs publish BlueStacks_bgp64\InstallDir. BlueStacks 5.22+ instead uses
		// BlueStacks_nxt with InstallDir (program files, holds HD-Adb.exe) and DataDir
		// (per-user instance data, does NOT hold it). Try every combination and keep the one
		// that actually contains HD-Adb.exe.
		struct Candidate { HKEY root; const wchar_t* key; const wchar_t* value; };
		static const Candidate candidates[] = {
			{ HKEY_LOCAL_MACHINE, L"SOFTWARE\\BlueStacks_bgp64", L"InstallDir" },
			{ HKEY_LOCAL_MACHINE, L"SOFTWARE\\BlueStacks_nxt",    L"InstallDir" },
			{ HKEY_LOCAL_MACHINE, L"SOFTWARE\\BlueStacks_nxt",    L"DataDir"    },
			{ HKEY_CURRENT_USER,  L"SOFTWARE\\BlueStacks_nxt",    L"InstallDir" },
			{ HKEY_CURRENT_USER,  L"SOFTWARE\\BlueStacks_nxt",    L"DataDir"    },
		};

		for (const auto& c : candidates)
		{
			std::wstring dir;
			if (!RegReadStringW(c.root, c.key, c.value, dir) || dir.empty())
				continue;
			if (dir.back() != L'\\' && dir.back() != L'/')
				dir.push_back(L'\\');
			std::wstring candidate = dir + L"HD-Adb.exe";
			if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
			{
				out = candidate;
				return true;
			}
		}
		return false;
	}

	static const char* UnityGamePackage() { return "com.axlebolt.standoff2"; }

	static bool s_adbServerWarmed = false;

	struct AdbMapsSource
	{
		const wchar_t* prefix;
		const wchar_t* suffix;
		const char* name;
		bool requiresRoot;
	};

	struct AdbMapsSearchResult
	{
		uintptr_t base = 0;
		size_t permissionDenied = 0;
		size_t rootUnavailable = 0;
		size_t noCandidate = 0;
		size_t commandFailed = 0;
	};

	static std::vector<std::string> ActiveAdbTransports(const std::string& devices)
	{
		std::istringstream input(devices);
		std::vector<std::string> active;
		std::string line;
		while (ReadProbeLine(input, line) && line != "List of devices attached") {
		}
		while (ReadProbeLine(input, line)) {
			std::istringstream row(line);
			std::string serial, state;
			if (row >> serial >> state && state == "device" &&
				serial.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.:[]%")
					== std::string::npos) {
				active.push_back(std::move(serial));
			}
		}
		return active;
	}

	static bool IsAdbMapsPermissionDenied(const std::string& output, std::string_view mapsPath)
	{
		std::istringstream input(output);
		for (std::string line; ReadProbeLine(input, line); ) {
			constexpr std::string_view denial = "Permission denied";
			if (line == denial || line == "cat: Permission denied")
				return true;
			if (line.starts_with("cat: ") && line.ends_with(denial) && line.find(mapsPath) != std::string::npos)
				return true;
		}
		return false;
	}

	static uintptr_t TryAdbReadMaps(const std::wstring& adbTarget, const std::string& serial,
		DWORD procPid, const AdbMapsSource& source, AdbMapsSearchResult& result)
	{
		const std::string mapsPath = "/proc/" + std::to_string(procPid) + "/maps";
		const std::wstring cmd = adbTarget + source.prefix +
			std::wstring(mapsPath.begin(), mapsPath.end()) + source.suffix;
		std::string dump;
		DWORD exitCode = 0;
		const bool exitCaptured = Win32RunCaptureWide(cmd, dump, 10000, &exitCode);

		bool hasMapsRows = false;
		const uintptr_t base = LibUnityBaseFromMapsText(dump, procPid, hasMapsRows);
		if (exitCaptured && exitCode == 0 && base) {
			Console::LogDiagnostic("Scanner: libunity base=0x%zX source=%s serial=%s pid=%lu",
				base, source.name, serial.c_str(), procPid);
			return base;
		}

		const char* status;
		if (IsAdbMapsPermissionDenied(dump, mapsPath)) {
			++result.permissionDenied;
			status = "permission_denied";
		} else if (source.requiresRoot && exitCaptured && exitCode == 127 &&
			dump.find("su: not found") != std::string::npos) {
			++result.rootUnavailable;
			status = "su_unavailable";
		} else if (exitCaptured && exitCode == 0 && hasMapsRows) {
			++result.noCandidate;
			status = "no_candidate";
		} else {
			++result.commandFailed;
			status = "command_failed";
		}
		const std::string exit = exitCaptured ? std::to_string(exitCode) : "unknown";
		Console::LogDiagnostic("Scanner: maps serial=%s pid=%lu source=%s status=%s exit=%s maps_rows=%d",
			serial.c_str(), procPid, source.name, status, exit.c_str(), hasMapsRows);
		return 0;
	}

	static AdbMapsSearchResult FindLibUnityBaseFromAdbMaps(const char* packageName)
	{
		if (!packageName || !packageName[0]) return {};
		std::wstring adbPath;
		if (!GetBlueStacksHdAdbPath(adbPath)) {
			Console::LogDiagnostic("Scanner: adb status=executable_not_found");
			return {};
		}
		const std::wstring adbQuoted = L"\"" + adbPath + L"\"";
		if (!s_adbServerWarmed) {
			std::string junk;
			Win32RunCaptureWide(adbQuoted + L" start-server", junk, 15000);
			s_adbServerWarmed = true;
		}

		DWORD exitCode = 0;
		std::string devices;
		if (!Win32RunCaptureWide(adbQuoted + L" devices -l", devices, 15000, &exitCode)) {
			Console::LogDiagnostic("Scanner: adb devices status=command_failed");
			return {};
		}
		if (exitCode != 0) {
			Console::LogDiagnostic("Scanner: adb devices status=command_failed exit=%lu", exitCode);
			return {};
		}
		const auto active = ActiveAdbTransports(devices);
		if (active.size() != 1) {
			Console::LogDiagnostic("Scanner: adb status=%s active_count=%zu",
				active.empty() ? "no_active_transport" : "ambiguous_transport", active.size());
			return {};
		}
		const auto& serial = active.front();
		const std::wstring adbTarget = adbQuoted + L" -s \"" + std::wstring(serial.begin(), serial.end()) + L"\"";
		Console::LogDiagnostic("Scanner: adb transport=%s", serial.c_str());

		const std::string_view package(packageName);
		const std::wstring pidCmd = adbTarget + L" shell pidof " + std::wstring(package.begin(), package.end());
		std::string pidOut;
		if (!Win32RunCaptureWide(pidCmd, pidOut, 15000, &exitCode)) {
			Console::LogDiagnostic("Scanner: adb pidof transport=%s status=command_failed", serial.c_str());
			return {};
		}
		if (exitCode != 0) {
			Console::LogDiagnostic("Scanner: adb pidof transport=%s status=command_failed exit=%lu",
				serial.c_str(), exitCode);
			return {};
		}

		std::istringstream pidTokens(pidOut);
		std::vector<DWORD> pids;
		for (std::string token; pidTokens >> token;) {
			DWORD pid = 0;
			if (!ParseNumber(token, pid, 10) || pid == 0) {
				Console::LogDiagnostic("Scanner: adb pidof transport=%s status=invalid_output", serial.c_str());
				return {};
			}
			pids.push_back(pid);
		}
		if (pids.empty()) {
			Console::LogDiagnostic("Scanner: adb pidof transport=%s status=no_pid", serial.c_str());
			return {};
		}
		static constexpr AdbMapsSource sources[] = {
			{ L" exec-out cat ", L"", "adb_exec_out", false },
			{ L" shell cat ", L"", "adb_shell", false },
			{ L" shell su -c 'cat ", L"'", "adb_shell_su_c", true },
			{ L" shell su 0 cat ", L"", "adb_shell_su_0", true }
		};
		AdbMapsSearchResult result;
		for (DWORD procPid : pids) {
			AdbMapsSearchResult attempts;
			for (const auto& source : sources) {
				if (source.requiresRoot && !attempts.permissionDenied) break;
				result.base = TryAdbReadMaps(adbTarget, serial, procPid, source, attempts);
				if (result.base) return result;
				if (attempts.noCandidate) break;
			}
			if (attempts.noCandidate) ++result.noCandidate;
			else if (attempts.permissionDenied) {
				++result.permissionDenied;
				if (attempts.rootUnavailable) ++result.rootUnavailable;
			}
			else ++result.commandFailed;
		}
		return result;
	}

	static LibUnitySearchFailure ClassifyLibUnitySearchFailure(const AdbMapsSearchResult& maps, bool vmmScanned)
	{
		if (maps.permissionDenied) {
			return maps.rootUnavailable == maps.permissionDenied ?
				LibUnitySearchFailure::RootUnavailable : LibUnitySearchFailure::PermissionDenied;
		}
		if (maps.noCandidate || !vmmScanned) return LibUnitySearchFailure::NotFound;
		return LibUnitySearchFailure::VmmEmpty;
	}

	LibUnitySearchResult FindLibUnity()
	{
		[[maybe_unused]] static bool s_logged = []()
		{
			Console::LogInitLine("Scanner::FindLibUnity: mem_ready means VM captured and read/translate functions available\r\n");
			return true;
		}();

		const auto maps = FindLibUnityBaseFromAdbMaps(UnityGamePackage());
		if (maps.base)
			return { maps.base, LibUnitySearchFailure::None };

		const bool vmmScanned = s_memory && s_memory->IsReadyToRead();
		const size_t fromGuestMemory = vmmScanned ? FindLibUnityBaseFromGuestMemory() : 0;
		if (fromGuestMemory) {
			Console::LogDiagnostic("Scanner: libunity base=0x%zX source=guest_memory", fromGuestMemory);
			return { fromGuestMemory, LibUnitySearchFailure::None };
		}

		Console::LogDiagnostic("Scanner: libunity search maps_denied=%zu maps_su_unavailable=%zu maps_no_candidate=%zu maps_failed=%zu vmm=%s",
			maps.permissionDenied, maps.rootUnavailable, maps.noCandidate, maps.commandFailed, vmmScanned ? "empty" : "not_ready");
		return { 0, ClassifyLibUnitySearchFailure(maps, vmmScanned) };
	}
}
