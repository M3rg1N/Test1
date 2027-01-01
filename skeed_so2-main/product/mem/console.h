#pragma once

#include <string>
#include <vector>

namespace Console
{
	enum class InitStage { Hook, ClientWorld, Camera, Transform };
	void LogInitStage(InitStage stage) noexcept;
	void LogInitLine(const char* line) noexcept;
	void LogDiagnostic(const char* format, ...) noexcept;

	void Log(const char* fmt, ...);
	void Log(const std::string& line);
	void Clear();
	std::vector<std::string> GetLines();
}
