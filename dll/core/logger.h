#pragma once

#include <string>

namespace glmod {

void InitLogger(const std::wstring& logFilePath);
void ShutdownLogger();
void LogInfo(const char* fmt, ...);
void LogWarn(const char* fmt, ...);
void LogError(const char* fmt, ...);

} // namespace glmod
