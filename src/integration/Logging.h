#pragma once

#ifdef _DEBUG

void ArchiveExistingLog(wchar_t const *path);
void Log(char const *message);
void CloseLogFile();
// Flushes buffered log output without blocking if the log lock is held.
void FlushLogFileIfFree();
void LogFatalIfFree(char const *message);
void LogTagFile(char const *text);
void CloseTagLogFile();

#else

inline void ArchiveExistingLog(wchar_t const *) { }
inline void Log(char const *) { }
inline void CloseLogFile() { }
inline void FlushLogFileIfFree() { }
inline void LogFatalIfFree(char const *) { }
inline void LogTagFile(char const *) { }
inline void CloseTagLogFile() { }

#endif
