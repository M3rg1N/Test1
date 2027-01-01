#include "memory.h"
#include "console.h"
#include "MinHook.h"
#include <thread>
#include <cstdio>
#include <cstring>
#include <chrono>

namespace mem
{
	static void LogHookResult(const char* step, MH_STATUS status) noexcept
	{
		const DWORD lastError = GetLastError();
		Console::LogDiagnostic("%s after: %s (%d) last_error=%lu",
			step, MH_StatusToString(status), static_cast<int>(status), lastError);
		SetLastError(lastError);
	}

	void* Memory::s_vm = nullptr;
	volatile long Memory::s_captured = 0;
	volatile long Memory::s_lock = 0;

	PGMPhysRead_t Memory::s_target_read = nullptr;
	PGMPhysSimpleWriteGCPhys_t Memory::s_target_write = nullptr;
	PGMPhysGCPtr2GCPhys_t Memory::s_target_convert = nullptr;
	VMMGetCpuById_t Memory::s_target_get_cpu = nullptr;
	CPUMGetGuestReg_t Memory::s_get_cr3 = nullptr;
	CPUMGetGuestReg_t Memory::s_get_cr0 = nullptr;
	CPUMGetGuestReg_t Memory::s_get_cr4 = nullptr;
	CPUMGetGuestReg_t Memory::s_get_efer = nullptr;
	uint64_t Memory::s_game_cr3 = 0;
	int Memory::s_paging_mode = 0;

	PGMPhysRead_t Memory::s_orig_read = nullptr;
	PGMPhysSimpleWriteGCPhys_t Memory::s_orig_write = nullptr;
	std::unordered_map<size_t, size_t> Memory::s_pageCache;
	SRWLOCK Memory::s_cacheLock = SRWLOCK_INIT;

	Memory::Memory() : m_init(false), m_owns_minhook(false), m_module(nullptr)
	{
	}

	Memory::~Memory()
	{
		Dispose();
	}

	bool Memory::IsReady() const
	{
		return InterlockedCompareExchange((volatile long*)&s_captured, 0, 0) == 1;
	}

	bool Memory::IsReadyToRead(ReadState* state) const
	{
		const bool captured = IsReady();
		const ReadState current{ captured ? s_vm : nullptr, s_target_get_cpu, s_target_convert, s_orig_read };
		if (state)
			*state = current;
		return captured && current.vm && current.get_cpu && current.convert && current.orig_read;
	}

	bool Memory::Init()
	{
		Console::LogDiagnostic("Memory::Init enter: last_error=%lu", GetLastError());
		if (m_init)
		{
			Console::LogInitLine("Memory::Init already initialized\r\n");
			return true;
		}

		Console::LogInitLine("MH_Initialize before\r\n");
		MH_STATUS status = MH_Initialize();
		LogHookResult("MH_Initialize", status);
		if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED)
		{
			snprintf(m_last_error, sizeof(m_last_error), "MH_Initialize=%d", (int)status);
			return false;
		}
		// Remember whether *we* brought MinHook up. If it was already initialized by someone
		// else, Dispose() must not tear it down.
		m_owns_minhook = (status == MH_OK);

		Console::LogInitLine("LoadTargets before\r\n");
		const bool loaded = LoadTargets();
		const DWORD loadError = GetLastError();
		Console::LogDiagnostic("LoadTargets after: %s last_error=%lu", loaded ? "true" : "false", loadError);
		if (!loaded)
		{
			Dispose();
			return false;
		}

		Console::LogInitLine("CreateHooks before\r\n");
		const bool created = CreateHooks();
		const DWORD createError = GetLastError();
		Console::LogDiagnostic("CreateHooks after: %s last_error=%lu", created ? "true" : "false", createError);
		if (!created)
		{
			Dispose();
			return false;
		}

		Console::LogInitLine("m_init = true before\r\n");
		m_init = true;
		Console::LogInitLine("m_init = true after\r\n");
		return true;
	}

	bool Memory::LoadTargets()
	{
		if (!GetModuleHandleExA(0, "BstkVMM.dll", &m_module))
			m_module = LoadLibraryA("BstkVMM.dll");
		if (!m_module)
		{
			char exe[MAX_PATH] = {};
			GetModuleFileNameA(nullptr, exe, MAX_PATH);
			const char* base = strrchr(exe, '\\');
			snprintf(m_last_error, sizeof(m_last_error), "BstkVMM.dll not loaded (err %lu) in %s",
				GetLastError(), base ? base + 1 : exe);
			return false;
		}

		const char* names[] = { "PGMPhysRead", "PGMPhysSimpleWriteGCPhys", "PGMPhysGCPtr2GCPhys", "VMMGetCpuById" };
		void* ptrs[4] = {};
		for (int i = 0; i < 4; i++)
		{
			if (!GetFunction(m_module, names[i], &ptrs[i]))
			{
				snprintf(m_last_error, sizeof(m_last_error), "export %s missing in BstkVMM.dll", names[i]);
				return false;
			}
		}
		s_target_read = (PGMPhysRead_t)ptrs[0];
		s_target_write = (PGMPhysSimpleWriteGCPhys_t)ptrs[1];
		s_target_convert = (PGMPhysGCPtr2GCPhys_t)ptrs[2];
		s_target_get_cpu = (VMMGetCpuById_t)ptrs[3];

		void* p_cr3 = nullptr;
		if (GetFunction(m_module, "CPUMGetGuestCR3", &p_cr3))
			s_get_cr3 = (CPUMGetGuestReg_t)p_cr3;
#ifdef _WIN64
		s_get_cr0 = reinterpret_cast<CPUMGetGuestReg_t>(GetProcAddress(m_module, "CPUMGetGuestCR0"));
		s_get_cr4 = reinterpret_cast<CPUMGetGuestReg_t>(GetProcAddress(m_module, "CPUMGetGuestCR4"));
		s_get_efer = reinterpret_cast<CPUMGetGuestReg_t>(GetProcAddress(m_module, "CPUMGetGuestEFER"));
#endif

		return true;
	}

	bool Memory::GetFunction(HMODULE mod, const char* name, void** ptr)
	{
		if (!mod || !name || !ptr)
			return false;
		FARPROC addr = GetProcAddress(mod, name);
		if (addr)
		{
			*ptr = (void*)addr;
			return true;
		}
		return false;
	}

	bool Memory::CreateHooks()
	{
		void* org_read;
		Console::LogInitLine("MH_CreateHook(read) before\r\n");
		MH_STATUS st = MH_CreateHook(s_target_read, DetourRead, &org_read);
		LogHookResult("MH_CreateHook(read)", st);
		if (st != MH_OK && st != MH_ERROR_ALREADY_CREATED)
		{
			snprintf(m_last_error, sizeof(m_last_error), "MH_CreateHook(PGMPhysRead)=%d", (int)st);
			return false;
		}
		if (st == MH_OK) s_orig_read = (PGMPhysRead_t)org_read;

		void* org_write;
		Console::LogInitLine("MH_CreateHook(write) before\r\n");
		st = MH_CreateHook(s_target_write, DetourWrite, &org_write);
		LogHookResult("MH_CreateHook(write)", st);
		if (st != MH_OK && st != MH_ERROR_ALREADY_CREATED)
		{
			snprintf(m_last_error, sizeof(m_last_error), "MH_CreateHook(PGMPhysSimpleWriteGCPhys)=%d", (int)st);
			return false;
		}
		if (st == MH_OK) s_orig_write = (PGMPhysSimpleWriteGCPhys_t)org_write;

		Console::LogInitLine("MH_EnableHook before\r\n");
		st = MH_EnableHook(MH_ALL_HOOKS);
		LogHookResult("MH_EnableHook", st);
		if (st != MH_OK && st != MH_ERROR_ENABLED)
		{
			snprintf(m_last_error, sizeof(m_last_error), "MH_EnableHook=%d", (int)st);
			return false;
		}
		return true;
	}

	int __cdecl Memory::DetourRead(void* vm, size_t addr, void* buf, size_t size)
	{
		static volatile long logged = 0;
		const bool logFirstRead = InterlockedCompareExchange(&logged, 1, 0) == 0;
		if (logFirstRead)
			Console::LogDiagnostic("DetourRead first call: vm=%p guest_phys=0x%zX size=%zu", vm, addr, size);

		Capture(vm);

		if (!s_orig_read)
			return -1;

		const int result = s_orig_read(vm, addr, buf, size);
		if (logFirstRead)
			Console::LogDiagnostic("DetourRead orig returned %d: guest_phys=0x%zX size=%zu", result, addr, size);
		return result;
	}

	int __cdecl Memory::DetourWrite(void* vm, size_t addr, void* buf, size_t size)
	{
		static volatile long logged = 0;
		if (InterlockedCompareExchange(&logged, 1, 0) == 0)
			Console::LogInitLine("DetourWrite first call\r\n");

		Capture(vm);

		static volatile long logged_orig = 0;
		if (InterlockedCompareExchange(&logged_orig, 1, 0) == 0)
		{
			char line[96];
			snprintf(line, sizeof(line), "DetourWrite before orig, s_orig_write=%p\r\n", (void*)s_orig_write);
			Console::LogInitLine(line);
		}

		if (!s_orig_write)
			return -1;

		int r = s_orig_write(vm, addr, buf, size);

		static volatile long logged_ret = 0;
		if (InterlockedCompareExchange(&logged_ret, 1, 0) == 0)
		{
			char line[96];
			snprintf(line, sizeof(line), "DetourWrite orig returned %d\r\n", r);
			Console::LogInitLine(line);
		}

		return r;
	}

	void Memory::Capture(void* vm)
	{
		if (InterlockedCompareExchange((volatile long*)&s_captured, 0, 0) == 1)
			return;
		while (InterlockedExchange(&s_lock, 1) != 0)
			std::this_thread::yield();
		if (s_captured == 0)
		{
			s_vm = vm;
			InterlockedExchange(&s_captured, 1);
		}
		InterlockedExchange(&s_lock, 0);
	}

	bool Memory::WaitCapture(int timeout)
	{
		auto start = std::chrono::steady_clock::now();
		while (!IsReady())
		{
			auto elapsed = std::chrono::steady_clock::now() - start;
			if (std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() > timeout)
				return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		return true;
	}

	bool Memory::ToPhys(size_t virt, size_t* phys)
	{
		static volatile long logged = 0;
		if (InterlockedCompareExchange(&logged, 1, 0) == 0)
			Console::LogInitLine("Memory::ToPhys first call\r\n");

		if (!phys || !s_vm)
			return false;
		*phys = 0;
		for (int i = 0; i < 4; i++)
		{
			void* cpu = s_target_get_cpu(s_vm, i);
			if (!cpu)
				continue;
			size_t tmp = 0;
			if (s_target_convert(cpu, virt, &tmp) == 0)
			{
				*phys = tmp;
				return true;
			}
		}
		return false;
	}

	bool Memory::PhysRead(uint64_t phys, void* buf, size_t size)
	{
		return s_orig_read && s_vm && s_orig_read(s_vm, (size_t)phys, buf, size) == 0;
	}

	bool Memory::Walk(uint64_t cr3, int mode, size_t va, size_t* phys, TestTranslationSample* trace)
	{
		const auto readEntry = [trace](uint64_t gpa, auto* entry, size_t width)
		{
			if (!trace)
				return PhysRead(gpa, entry, width);

			auto& step = trace->entries[trace->entryCount++];
			step.gpa = gpa;
			step.width = width;
			if (!s_vm || !s_orig_read)
				return false;
			step.status = s_orig_read(s_vm, static_cast<size_t>(gpa), entry, width);
			if (*step.status != 0)
				return false;
			step.value = *entry;
			return true;
		};

		const uint64_t ADDR = 0x000FFFFFFFFFF000ull;
		uint64_t v = (uint64_t)va;
		if (mode == 3)
		{
			uint64_t e = 0;
			if (!readEntry((cr3 & ADDR) + ((v >> 39) & 0x1FF) * 8, &e, 8) || !(e & 1)) return false;
			if (!readEntry((e & ADDR) + ((v >> 30) & 0x1FF) * 8, &e, 8) || !(e & 1)) return false;
			if (e & 0x80) { *phys = (size_t)((e & 0x000FFFFFC0000000ull) | (v & 0x3FFFFFFF)); return true; }
			if (!readEntry((e & ADDR) + ((v >> 21) & 0x1FF) * 8, &e, 8) || !(e & 1)) return false;
			if (e & 0x80) { *phys = (size_t)((e & 0x000FFFFFFFE00000ull) | (v & 0x1FFFFF)); return true; }
			if (!readEntry((e & ADDR) + ((v >> 12) & 0x1FF) * 8, &e, 8) || !(e & 1)) return false;
			*phys = (size_t)((e & ADDR) | (v & 0xFFF));
			return true;
		}
		if (mode == 2)
		{
			uint64_t e = 0;
			if (!readEntry((cr3 & 0xFFFFFFE0ull) + ((v >> 30) & 3) * 8, &e, 8) || !(e & 1)) return false;
			if (!readEntry((e & ADDR) + ((v >> 21) & 0x1FF) * 8, &e, 8) || !(e & 1)) return false;
			if (e & 0x80) { *phys = (size_t)((e & 0x000FFFFFFFE00000ull) | (v & 0x1FFFFF)); return true; }
			if (!readEntry((e & ADDR) + ((v >> 12) & 0x1FF) * 8, &e, 8) || !(e & 1)) return false;
			*phys = (size_t)((e & ADDR) | (v & 0xFFF));
			return true;
		}
		if (mode == 1)
		{
			uint32_t e = 0;
			if (!readEntry((cr3 & 0xFFFFF000ull) + ((v >> 22) & 0x3FF) * 4, &e, 4) || !(e & 1)) return false;
			if (e & 0x80) { *phys = (size_t)((e & 0xFFC00000u) | (v & 0x3FFFFF)); return true; }
			if (!readEntry((uint64_t)(e & 0xFFFFF000u) + ((v >> 12) & 0x3FF) * 4, &e, 4) || !(e & 1)) return false;
			*phys = (size_t)((e & 0xFFFFF000u) | (v & 0xFFF));
			return true;
		}
		return false;
	}

	static TestPhysicalRead ReadTestMarker(const Memory::ReadState& state, uint64_t gpa)
	{
		TestPhysicalRead result;
		std::array<uint8_t, kTestMarkerSize> bytes{};
		result.status = state.orig_read(state.vm, static_cast<size_t>(gpa), bytes.data(), bytes.size());
		if (*result.status == 0)
			result.bytes = bytes;
		return result;
	}

	TestPagingRegisters Memory::ReadTestPagingRegisters(void* cpu)
	{
		TestPagingRegisters result;
		if (s_get_cr0) result.cr0 = s_get_cr0(cpu);
		if (s_get_cr4) result.cr4 = s_get_cr4(cpu);
		if (s_get_efer) result.efer = s_get_efer(cpu);
		return result;
	}

	static std::optional<TestPagingMode> DetectTestPagingMode(const TestPagingRegisters& registers)
	{
		// Intel SDM Vol. 3A, ch. 4. LMA describes the active IA-32e state.
		constexpr uint64_t paging = 1ull << 31;
		constexpr uint64_t pae = 1ull << 5;
		constexpr uint64_t la57 = 1ull << 12;
		constexpr uint64_t longModeActive = 1ull << 10;

		if (!registers.cr0 || !registers.cr4 || !registers.efer || !(*registers.cr0 & paging))
			return std::nullopt;
		if (*registers.efer & longModeActive)
		{
			if (!(*registers.cr4 & pae) || (*registers.cr4 & la57))
				return std::nullopt;
			return TestPagingMode::FourLevel;
		}
		return *registers.cr4 & pae ? TestPagingMode::Pae : TestPagingMode::Legacy;
	}

	bool CaptureTestPageWalk(const Memory& memory, const TestPagingContext& context,
		uint64_t va, TestTranslationSample& out)
	{
		Memory::ReadState state{};
		if (!out.cr3Before || !context.mode || out.context.vcpuId != context.vcpuId ||
			out.context.mode != context.mode || out.va != va || out.size != kTestMarkerSize ||
			out.cr3After || !memory.IsReadyToRead(&state))
			return false;

		switch (*context.mode)
		{
		case TestPagingMode::Legacy:
		case TestPagingMode::Pae:
			if (va > UINT32_MAX)
				return false;
			break;
		case TestPagingMode::FourLevel:
			if ((va >> 47) != 0 && (va >> 47) != 0x1FFFF)
				return false;
			break;
		default:
			return false;
		}

		out.entryCount = 0;
		out.walkGpa.reset();
		out.walkRead = {};
		size_t phys = 0;
		if (!Memory::Walk(*out.cr3Before, static_cast<int>(*context.mode), static_cast<size_t>(va), &phys, &out))
			return false;
		out.walkGpa = phys;
		out.walkRead = ReadTestMarker(state, phys);
		return true;
	}

	bool ProbeTestTranslation(const Memory& memory, const TestPagingContext& context,
		uint64_t va, size_t sampleSize, TestTranslationSample& out)
	{
		out = {};
		out.context = context;
		out.va = va;
		out.size = sampleSize;
		Memory::ReadState state{};
		if (context.vcpuId < 0 || (context.detectMode && context.mode) ||
			!va || va > SIZE_MAX || sampleSize != kTestMarkerSize ||
			(va & 0xFFF) > 0x1000 - sampleSize || !memory.IsReadyToRead(&state))
			return false;

		void* cpu = state.get_cpu(state.vm, context.vcpuId);
		if (!cpu)
			return false;

		if (Memory::s_get_cr3)
			out.cr3Before = Memory::s_get_cr3(cpu);
		if (context.detectMode)
		{
			out.registersBefore = Memory::ReadTestPagingRegisters(cpu);
			out.context.mode = DetectTestPagingMode(out.registersBefore);
		}

		size_t phys = 0;
		out.convertStatus = state.convert(cpu, static_cast<size_t>(va), &phys);
		if (*out.convertStatus == 0)
		{
			out.vmmGpa = phys;
			out.vmmRead = ReadTestMarker(state, phys);
		}
		CaptureTestPageWalk(memory, out.context, va, out);

		if (context.detectMode)
			out.registersAfter = Memory::ReadTestPagingRegisters(cpu);
		if (Memory::s_get_cr3)
			out.cr3After = Memory::s_get_cr3(cpu);
		return true;
	}

	bool Memory::PinProcess(size_t va, const void* expect, size_t len, int timeout_ms)
	{
		if (!s_get_cr3 || !s_vm || !expect || len == 0 || len > 64) return false;
		auto start = std::chrono::steady_clock::now();
		unsigned char got[64];
		while (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() < timeout_ms)
		{
			for (int i = 0; i < 8; i++)
			{
				void* cpu = s_target_get_cpu(s_vm, i);
				if (!cpu) continue;
				uint64_t cr3 = s_get_cr3(cpu);
				if (!cr3) continue;
				for (int mode = 3; mode >= 1; mode--)
				{
					size_t phys = 0;
					if (!Walk(cr3, mode, va, &phys)) continue;
					if (!PhysRead(phys, got, len) || memcmp(got, expect, len) != 0) continue;
					s_game_cr3 = cr3;
					s_paging_mode = mode;
					ClearCache();
					return true;
				}
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return false;
	}

	bool Memory::Translate(size_t virtAddr, size_t* physAddr, TranslationStats* stats)
	{
		[[maybe_unused]] static bool s_logged = []()
		{
			Console::LogInitLine("Memory::Translate first call\r\n");
			return true;
		}();

		if (!physAddr || !s_vm || virtAddr == 0)
			return false;
		*physAddr = 0;
		size_t vpn = virtAddr >> 12;
		size_t offset = virtAddr & 0xFFF;
		{
			AcquireSRWLockExclusive(&s_cacheLock);
			auto it = s_pageCache.find(vpn);
			if (it != s_pageCache.end())
			{
				*physAddr = it->second + offset;
				ReleaseSRWLockExclusive(&s_cacheLock);
				return true;
			}
			ReleaseSRWLockExclusive(&s_cacheLock);
		}
		if (s_game_cr3)
		{
			size_t phys = 0;
			if (!Walk(s_game_cr3, s_paging_mode, virtAddr, &phys)) return false;
			{
				AcquireSRWLockExclusive(&s_cacheLock);
				try
				{
					s_pageCache[vpn] = phys - offset;
				}
				catch (...)
				{
					ReleaseSRWLockExclusive(&s_cacheLock);
					throw;
				}
				ReleaseSRWLockExclusive(&s_cacheLock);
			}
			*physAddr = phys;
			return true;
		}
		for (int retry = 0; retry < 2; retry++)
		{
			for (int i = 0; i < 4; i++)
			{
				void* cpu = s_target_get_cpu(s_vm, i);
				if (!cpu)
				{
					if (stats) ++stats->missingCpu;
					continue;
				}
				size_t tempPhys = 0;
				const int rc = s_target_convert(cpu, virtAddr, &tempPhys);
				if (rc != 0)
				{
					if (stats && stats->conversionFailures++ == 0)
						stats->firstFailureStatus = rc;
					continue;
				}
				if (tempPhys != 0)
				{
					size_t physPageBase = tempPhys - offset;
					{
						AcquireSRWLockExclusive(&s_cacheLock);
						try
						{
							s_pageCache[vpn] = physPageBase;
						}
						catch (...)
						{
							ReleaseSRWLockExclusive(&s_cacheLock);
							throw;
						}
						ReleaseSRWLockExclusive(&s_cacheLock);
					}
					*physAddr = tempPhys;
					return true;
				}
				if (stats) ++stats->zeroPhysicalAddresses;
			}
			if (retry == 0)
				std::this_thread::yield();
		}
		return false;
	}

	bool Memory::Read(size_t addr, void* buf, size_t size, size_t* untranslatedAddr, TranslationStats* stats)
	{
		if (untranslatedAddr)
			*untranslatedAddr = 0;
		if (!buf || size == 0 || !IsReadyToRead() || addr < 0x10000)
			return false;
		unsigned char* currentBuf = (unsigned char*)buf;
		size_t currentAddr = addr;
		size_t bytesRemaining = size;
		while (bytesRemaining > 0)
		{
			size_t bytesUntilPageBoundary = 0x1000 - (currentAddr & 0xFFF);
			size_t bytesToRead = (bytesRemaining < bytesUntilPageBoundary) ? bytesRemaining : bytesUntilPageBoundary;
			size_t physAddr = 0;
			if (!Translate(currentAddr, &physAddr, stats))
			{
				{
					AcquireSRWLockExclusive(&s_cacheLock);
					s_pageCache.erase(currentAddr >> 12);
					ReleaseSRWLockExclusive(&s_cacheLock);
				}
				if (!Translate(currentAddr, &physAddr, stats))
				{
					if (untranslatedAddr)
						*untranslatedAddr = currentAddr;
					return false;
				}
			}
			if (s_orig_read(s_vm, physAddr, currentBuf, bytesToRead) != 0)
			{
				{
					AcquireSRWLockExclusive(&s_cacheLock);
					s_pageCache.erase(currentAddr >> 12);
					ReleaseSRWLockExclusive(&s_cacheLock);
				}
				return false;
			}
			bytesRemaining -= bytesToRead;
			currentAddr += bytesToRead;
			currentBuf += bytesToRead;
		}
		return true;
	}

	bool Memory::Write(size_t addr, const void* data, size_t size)
	{
		if (!data || size == 0 || !IsReady() || addr < 0x10000)
			return false;
		const unsigned char* currentData = (const unsigned char*)data;
		size_t currentAddr = addr;
		size_t bytesRemaining = size;
		while (bytesRemaining > 0)
		{
			size_t bytesUntilPageBoundary = 0x1000 - (currentAddr & 0xFFF);
			size_t bytesToWrite = (bytesRemaining < bytesUntilPageBoundary) ? bytesRemaining : bytesUntilPageBoundary;
			size_t physAddr = 0;
			if (!Translate(currentAddr, &physAddr, nullptr))
			{
				{
					AcquireSRWLockExclusive(&s_cacheLock);
					s_pageCache.erase(currentAddr >> 12);
					ReleaseSRWLockExclusive(&s_cacheLock);
				}
				if (!Translate(currentAddr, &physAddr, nullptr))
					return false;
			}
			if (s_orig_write(s_vm, physAddr, (void*)currentData, bytesToWrite) != 0)
			{
				{
					AcquireSRWLockExclusive(&s_cacheLock);
					s_pageCache.erase(currentAddr >> 12);
					ReleaseSRWLockExclusive(&s_cacheLock);
				}
				return false;
			}
			bytesRemaining -= bytesToWrite;
			currentAddr += bytesToWrite;
			currentData += bytesToWrite;
		}
		return true;
	}

	void Memory::ClearCache()
	{
		AcquireSRWLockExclusive(&s_cacheLock);
		s_pageCache.clear();
		ReleaseSRWLockExclusive(&s_cacheLock);
	}

	void Memory::Dispose()
	{
		if (!m_init && !m_module && !m_owns_minhook)
			return;

		// Order matters: the trampolines (s_orig_read / s_orig_write) live INSIDE BstkVMM.dll.
		// Remove the hooks before FreeLibrary, otherwise we keep calling into freed code and
		// IsReady() would keep reporting "ready" with a dangling s_vm.
		if (s_target_read && s_orig_read)
		{
			MH_DisableHook(s_target_read);
			MH_RemoveHook(s_target_read);
		}
		if (s_target_write && s_orig_write)
		{
			MH_DisableHook(s_target_write);
			MH_RemoveHook(s_target_write);
		}
		if (m_owns_minhook)
			MH_Uninitialize();

		s_orig_read = nullptr;
		s_orig_write = nullptr;
		s_target_read = nullptr;
		s_target_write = nullptr;
		s_target_convert = nullptr;
		s_target_get_cpu = nullptr;
		s_get_cr3 = nullptr;
		s_get_cr0 = nullptr;
		s_get_cr4 = nullptr;
		s_get_efer = nullptr;
		s_vm = nullptr;
		s_game_cr3 = 0;
		s_paging_mode = 0;
		InterlockedExchange(&s_captured, 0);
		InterlockedExchange(&s_lock, 0);
		ClearCache();

		if (m_module)
		{
			FreeLibrary(m_module);
			m_module = nullptr;
		}
		m_owns_minhook = false;
		m_init = false;
	}
}
