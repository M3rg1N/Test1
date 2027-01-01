#include "console.h"
#include "../../diagnostics/product_log.h"
#include <bitset>
#include <cstdarg>
#include <cstdio>
#include <iterator>
#include <mutex>

namespace Console
{
	static std::vector<std::string> s_lines;
	static std::mutex s_mutex;
	static const size_t s_maxLines = 512;

#ifdef _WINDLL
	static SRWLOCK s_initLock = SRWLOCK_INIT;
#endif

	void LogInitLine(const char* line) noexcept
	{
#ifdef _WINDLL
		if (line)
			ProductLog::Write(line);
#endif
	}

	void LogDiagnostic(const char* format, ...) noexcept
	{
#ifdef _WINDLL
		va_list args;
		va_start(args, format);
		ProductLog::TraceV(ProductLog::normalWaitMs, format, args);
		va_end(args);
#endif
	}

	void LogInitStage(InitStage stage) noexcept
	{
#ifdef _WINDLL
		static constexpr const char* lines[] = {
			"Install hook\r\n",
			"Find ClientWorld\r\n",
			"Find camera\r\n",
			"Traverse Transform\r\n"
		};
		static std::bitset<std::size(lines)> written;
		const size_t index = static_cast<size_t>(stage);
		if (index >= std::size(lines)) return;

		const DWORD lastError = GetLastError();
		AcquireSRWLockExclusive(&s_initLock);
		if (!written[index])
			written[index] = ProductLog::Write(lines[index]);
		ReleaseSRWLockExclusive(&s_initLock);
		SetLastError(lastError);
#endif
	}

	void Log(const char* fmt, ...)
	{
		if (!fmt) return;
		char buf[1024] = {};
		va_list args;
		va_start(args, fmt);
		const int result = vsnprintf(buf, sizeof(buf), fmt, args);
		va_end(args);
		if (result < 0) return;
		Log(std::string(buf));
	}

	void Log(const std::string& line)
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		s_lines.push_back(line);
		if (s_lines.size() > s_maxLines)
			s_lines.erase(s_lines.begin());
	}

	void Clear()
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		s_lines.clear();
	}

	std::vector<std::string> GetLines()
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		return s_lines;
	}
}
