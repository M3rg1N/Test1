#include "kill_sound.h"
#include "configs.h"
#include "mem/console.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

namespace
{
	static constexpr size_t k_max_wav_bytes = 2 * 1024 * 1024;
	static std::atomic<bool> g_worker_stop{ false };

	static uint32_t read_u32_le(const uint8_t* p) {
		return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
	}
	static uint16_t read_u16_le(const uint8_t* p) {
		return (uint16_t)(p[0] | (p[1] << 8));
	}

	static bool read_file_w(const std::wstring& path, std::vector<uint8_t>& out)
	{
		std::ifstream ifs(path, std::ios::binary | std::ios::ate);
		if (!ifs) return false;
		std::streamoff sz = ifs.tellg();
		if (sz <= 0 || sz > (std::streamoff)k_max_wav_bytes) return false;
		out.resize((size_t)sz);
		ifs.seekg(0, std::ios::beg);
		if (!ifs.read(reinterpret_cast<char*>(out.data()), sz)) return false;
		return true;
	}

	static bool parse_wav_pcm16(const std::vector<uint8_t>& data, int& channels, int& sample_rate, std::vector<int16_t>& samples)
	{
		channels = 0;
		sample_rate = 0;
		samples.clear();
		if (data.size() < 12) return false;
		if (std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "WAVE", 4) != 0) return false;
		size_t off = 12;
		const uint8_t* d = data.data();
		const size_t len = data.size();
		bool got_fmt = false;
		uint16_t audio_format = 0;
		uint16_t bits = 0;
		uint16_t ch = 0;
		uint32_t rate = 0;
		size_t data_off = 0;
		size_t data_sz = 0;
		while (off + 8 <= len) {
			const uint8_t* chdr = d + off;
			uint32_t chunk_sz = read_u32_le(chdr + 4);
			off += 8;
			if (off + chunk_sz > len) return false;
			if (std::memcmp(chdr, "fmt ", 4) == 0) {
				if (chunk_sz < 16) return false;
				const uint8_t* f = d + off;
				audio_format = read_u16_le(f);
				ch = read_u16_le(f + 2);
				rate = read_u32_le(f + 4);
				bits = read_u16_le(f + 14);
				got_fmt = true;
			} else if (std::memcmp(chdr, "data", 4) == 0) {
				data_off = off;
				data_sz = chunk_sz;
			}
			off += chunk_sz + (chunk_sz & 1u);
		}
		if (!got_fmt || !data_off || !data_sz) return false;
		if (audio_format != 1 || bits != 16 || (ch != 1 && ch != 2)) return false;
		if (data_sz < sizeof(int16_t) || (data_sz % (sizeof(int16_t) * ch)) != 0) return false;
		samples.resize(data_sz / sizeof(int16_t));
		std::memcpy(samples.data(), d + data_off, data_sz);
		channels = (int)ch;
		sample_rate = (int)rate;
		return sample_rate > 0 && sample_rate < 384000;
	}

	// Один поток, последовательный waveOut + CALLBACK_NULL (без event) — стабильнее для BlueStacks / эмуляторов.
	static void play_pcm_blocking(std::vector<int16_t> samples, int channels, int sample_rate, float volume01)
	{
		float v = volume01;
		if (!(v >= 0.f)) v = 0.f;
		else if (v > 1.f) v = 1.f;
		for (auto& s : samples) {
			float x = (float)s * v;
			if (x > 32767.f) x = 32767.f;
			if (x < -32768.f) x = -32768.f;
			s = (int16_t)(x + (x >= 0 ? 0.5f : -0.5f));
		}
		WAVEFORMATEX wfx = {};
		wfx.wFormatTag = WAVE_FORMAT_PCM;
		wfx.nChannels = (WORD)channels;
		wfx.nSamplesPerSec = (DWORD)sample_rate;
		wfx.wBitsPerSample = 16;
		wfx.nBlockAlign = (WORD)(channels * sizeof(int16_t));
		wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
		wfx.cbSize = 0;
		HWAVEOUT hwo = nullptr;
		if (waveOutOpen(&hwo, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR || !hwo)
			return;
		WAVEHDR hdr = {};
		hdr.lpData = reinterpret_cast<LPSTR>(samples.data());
		hdr.dwBufferLength = (DWORD)(samples.size() * sizeof(int16_t));
		hdr.dwFlags = 0;
		if (waveOutPrepareHeader(hwo, &hdr, sizeof(hdr)) != MMSYSERR_NOERROR) {
			waveOutClose(hwo);
			return;
		}
		if (waveOutWrite(hwo, &hdr, sizeof(hdr)) != MMSYSERR_NOERROR) {
			waveOutUnprepareHeader(hwo, &hdr, sizeof(hdr));
			waveOutClose(hwo);
			return;
		}
		const DWORD totalBytes = hdr.dwBufferLength;
		const DWORD t0 = GetTickCount();
		for (;;) {
			MMTIME mmt = {};
			mmt.wType = TIME_BYTES;
			if (waveOutGetPosition(hwo, &mmt, sizeof(mmt)) == MMSYSERR_NOERROR && mmt.wType == TIME_BYTES && mmt.u.cb >= totalBytes)
				break;
			Sleep(5);
			if (g_worker_stop.load() || GetTickCount() - t0 > 120000) {
				waveOutReset(hwo);
				break;
			}
		}
		waveOutUnprepareHeader(hwo, &hdr, sizeof(hdr));
		waveOutClose(hwo);
	}

	struct PendingPlay {
		std::wstring path;
		float volume = 1.f;
	};

	static std::mutex g_q_mtx;
	static std::condition_variable g_q_cv;
	static std::deque<PendingPlay> g_q;
	static std::mutex g_worker_mtx;
	static std::thread g_worker;

	static void worker_loop()
	{
		for (;;) {
			PendingPlay job;
			{
				std::unique_lock<std::mutex> lk(g_q_mtx);
				g_q_cv.wait(lk, [] { return g_worker_stop.load() || !g_q.empty(); });
				if (g_worker_stop.load())
					break;
				job = std::move(g_q.front());
				g_q.pop_front();
			}
			std::vector<uint8_t> raw;
			if (!read_file_w(job.path, raw)) continue;
			int ch = 0, rate = 0;
			std::vector<int16_t> samples;
			if (!parse_wav_pcm16(raw, ch, rate, samples) || samples.empty()) continue;
			play_pcm_blocking(std::move(samples), ch, rate, job.volume);
		}
	}

	static bool ensure_worker()
	{
		if (g_worker.joinable())
			return true;
		g_worker_stop.store(false);
		try {
			g_worker = std::thread(worker_loop);
		} catch (const std::system_error& error) {
			Console::Log("Audio worker could not start: %s", error.what());
			return false;
		}
		return true;
	}
}

void kill_sound::scan_folder(std::vector<KillSoundItem>& out)
{
	out.clear();
	configs::ensure_directory();
	std::wstring dir = configs::get_killsound_dir_w();
	if (dir.empty()) return;
	CreateDirectoryW(dir.c_str(), nullptr);
	std::wstring pat = dir + L"\\*.wav";
	WIN32_FIND_DATAW fd = {};
	HANDLE h = FindFirstFileW(pat.c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do {
		if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
		std::wstring name = fd.cFileName;
		if (name.size() < 5) continue;
		KillSoundItem it;
		it.path = dir + L"\\" + name;
		std::wstring stem = name.substr(0, name.size() - 4);
		int n = WideCharToMultiByte(CP_UTF8, 0, stem.c_str(), -1, nullptr, 0, nullptr, nullptr);
		if (n > 1) {
			it.label_utf8.resize((size_t)n - 1);
			WideCharToMultiByte(CP_UTF8, 0, stem.c_str(), -1, it.label_utf8.data(), n, nullptr, nullptr);
		} else {
			it.label_utf8 = "sound";
		}
		out.push_back(std::move(it));
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	std::sort(out.begin(), out.end(), [](const KillSoundItem& a, const KillSoundItem& b) {
		return _stricmp(a.label_utf8.c_str(), b.label_utf8.c_str()) < 0;
	});
}

void kill_sound::play_file(const std::wstring& path, float volume01)
{
	std::lock_guard<std::mutex> workerLock(g_worker_mtx);
	if (!ensure_worker()) return;
	{
		std::lock_guard<std::mutex> lk(g_q_mtx);
		// Не копить очередь: при спаме киллов оставляем только последний запрос (меньше нагрузка на драйвер).
		g_q.clear();
		g_q.push_back(PendingPlay{ path, volume01 });
	}
	g_q_cv.notify_one();
}

void kill_sound::shutdown()
{
	std::lock_guard<std::mutex> workerLock(g_worker_mtx);
	if (!g_worker.joinable()) return;
	{
		std::lock_guard<std::mutex> queueLock(g_q_mtx);
		g_worker_stop.store(true);
		g_q.clear();
	}
	g_q_cv.notify_one();
	g_worker.join();
}
