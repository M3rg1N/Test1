#pragma once

#include "memory.h"
#include <string>
#include <string_view>
#include <vector>

namespace Scanner
{
	struct TestLoadRange
	{
		uint64_t begin, end;
	};

	struct TestMarker
	{
		uint64_t va = 0;
		std::array<uint8_t, mem::kTestMarkerSize> bytes{};
	};

	struct TestModuleReport
	{
		uint32_t pid = 0;
		std::array<uint8_t, mem::kTestMarkerSize> runId{};
		std::string name;
		uint64_t loadBias = 0;
		uint64_t pageSize = 0;
		std::vector<TestLoadRange> loads;
		std::array<TestMarker, 2> markers{};
	};

	enum class TestProbeResult { Inconclusive, Mismatch, VmmOnlyMatch, Match };

	bool ParseTestModuleReport(std::string_view text, TestModuleReport& out);
	TestProbeResult CompareTestTranslation(const TestModuleReport& expected,
		const mem::TestTranslationSample& observed);
	bool RunTestProbeIfRequested(HMODULE module, mem::Memory& memory);

	enum class LibUnitySearchFailure { None, PermissionDenied, RootUnavailable, NotFound, VmmEmpty };
	struct LibUnitySearchResult
	{
		size_t base;
		LibUnitySearchFailure failure;
	};

	void SetMemoryInstance(mem::Memory* memory);
	LibUnitySearchResult FindLibUnity();
}
