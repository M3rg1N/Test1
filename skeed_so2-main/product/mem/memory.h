#pragma once

#include <Windows.h>
#include <cstdint>
#include <cstddef>
#include <unordered_map>
#include <mutex>
#include <array>
#include <optional>

namespace mem
{
	inline constexpr size_t kTestMarkerSize = 16;

	enum class TestPagingMode { Legacy = 1, Pae = 2, FourLevel = 3 };

	struct TestPagingContext
	{
		int vcpuId = -1;
		std::optional<TestPagingMode> mode;
		bool detectMode = false;
	};

	struct TestPagingRegisters
	{
		std::optional<uint64_t> cr0, cr4, efer;
		bool operator==(const TestPagingRegisters&) const = default;
	};

	struct TestPhysicalRead
	{
		std::optional<int> status;
		std::optional<std::array<uint8_t, kTestMarkerSize>> bytes;
	};

	struct TestPageEntry
	{
		uint64_t gpa = 0;
		size_t width = 0;
		std::optional<int> status;
		std::optional<uint64_t> value;
	};

	struct TestTranslationSample
	{
		TestPagingContext context;
		uint64_t va = 0;
		size_t size = 0;
		std::optional<uint64_t> cr3Before, cr3After;
		TestPagingRegisters registersBefore, registersAfter;
		std::optional<int> convertStatus;
		std::optional<uint64_t> vmmGpa, walkGpa;
		TestPhysicalRead vmmRead, walkRead;
		std::array<TestPageEntry, 4> entries{};
		size_t entryCount = 0;
	};

	class Memory;
	// Samples one vCPU directly. A successful call can still contain failing VMM statuses.
	bool ProbeTestTranslation(const Memory& memory, const TestPagingContext& context,
		uint64_t va, size_t sampleSize, TestTranslationSample& out);
	// Appends the walk before the probe closes the sample with its final CR3 read.
	bool CaptureTestPageWalk(const Memory& memory, const TestPagingContext& context,
		uint64_t va, TestTranslationSample& out);

	struct TranslationStats
	{
		size_t missingCpu = 0;
		size_t conversionFailures = 0;
		size_t zeroPhysicalAddresses = 0;
		int firstFailureStatus = 0;
	};

	// Function pointer types for BstkVMM.dll
	typedef int(__cdecl* PGMPhysRead_t)(void* vm, size_t addr, void* buf, size_t size);
	typedef int(__cdecl* PGMPhysSimpleWriteGCPhys_t)(void* vm, size_t addr, void* buf, size_t size);
	typedef int(__cdecl* PGMPhysGCPtr2GCPhys_t)(void* cpu, size_t virt, size_t* phys);
	typedef void*(__cdecl* VMMGetCpuById_t)(void* vm, int id);
	typedef uint64_t(__cdecl* CPUMGetGuestReg_t)(void* vcpu);

	class Memory
	{
	private:
		static void* s_vm;
		static volatile long s_captured;
		static volatile long s_lock;
		bool m_init;
		bool m_owns_minhook;

		static PGMPhysRead_t s_target_read;
		static PGMPhysSimpleWriteGCPhys_t s_target_write;
		static PGMPhysGCPtr2GCPhys_t s_target_convert;
		static VMMGetCpuById_t s_target_get_cpu;
		static CPUMGetGuestReg_t s_get_cr3;
		static CPUMGetGuestReg_t s_get_cr0, s_get_cr4, s_get_efer;
		static TestPagingRegisters ReadTestPagingRegisters(void* cpu);
		static uint64_t s_game_cr3;
		static int s_paging_mode; // 1 = 32-bit, 2 = PAE, 3 = 4-level

		static bool PhysRead(uint64_t phys, void* buf, size_t size);
		static bool Walk(uint64_t cr3, int mode, size_t va, size_t* phys,
			TestTranslationSample* trace = nullptr);
		friend bool ProbeTestTranslation(const Memory&, const TestPagingContext&, uint64_t, size_t,
			TestTranslationSample&);
		friend bool CaptureTestPageWalk(const Memory&, const TestPagingContext&, uint64_t,
			TestTranslationSample&);

		static PGMPhysRead_t s_orig_read;
		static PGMPhysSimpleWriteGCPhys_t s_orig_write;

		HMODULE m_module;

		static std::unordered_map<size_t, size_t> s_pageCache;
		static SRWLOCK s_cacheLock;

		static int __cdecl DetourRead(void* vm, size_t addr, void* buf, size_t size);
		static int __cdecl DetourWrite(void* vm, size_t addr, void* buf, size_t size);
		static void Capture(void* vm);

		bool LoadTargets();
		bool GetFunction(HMODULE mod, const char* name, void** ptr);
		bool CreateHooks();
		bool ToPhys(size_t virt, size_t* phys);
		bool Translate(size_t virtAddr, size_t* physAddr, TranslationStats* stats);

	public:
		struct ReadState
		{
			void* vm = nullptr;
			VMMGetCpuById_t get_cpu = nullptr;
			PGMPhysGCPtr2GCPhys_t convert = nullptr;
			PGMPhysRead_t orig_read = nullptr;
		};

		Memory();
		~Memory();

		bool IsReady() const;
		bool IsReadyToRead(ReadState* state = nullptr) const;
		bool Init();
		char m_last_error[160] = "none";
		bool WaitCapture(int timeout = 3000);
		bool Read(size_t addr, void* buf, size_t size, size_t* untranslatedAddr = nullptr, TranslationStats* stats = nullptr);
		bool Write(size_t addr, const void* data, size_t size);
		void Dispose();
		void ClearCache();
		bool HasGuestCr3() const { return s_get_cr3 != nullptr; }
		// Locks translation to the game's address space: finds the vCPU CR3 under which `va` reads as `expect`.
		bool PinProcess(size_t va, const void* expect, size_t len, int timeout_ms);
		bool IsPinned() const { return s_game_cr3 != 0; }
		uint64_t PinnedCr3() const { return s_game_cr3; }
		int PagingMode() const { return s_paging_mode; }
	};
}
