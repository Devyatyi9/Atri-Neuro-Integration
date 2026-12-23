#include "Logging.h"

#ifdef _DEBUG

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "PluginConfig.h"

namespace {

std::mutex g_LogFileMutex;
FILE *g_LogFile = nullptr;
bool g_LogClosed = false;

std::mutex g_TagLogMutex;
FILE *g_TagLogFile = nullptr;
bool g_TagLogClosed = false;

std::wstring FormatArchiveStamp(wchar_t const *path) {
	WIN32_FILE_ATTRIBUTE_DATA info = {};
	SYSTEMTIME stamp = {};
	if (GetFileAttributesExW(path, GetFileExInfoStandard, &info)) {
		FILETIME local = {};
		if (FileTimeToLocalFileTime(&info.ftLastWriteTime, &local)) {
			FileTimeToSystemTime(&local, &stamp);
		}
	}
	if (stamp.wYear == 0) {
		GetLocalTime(&stamp);
	}
	wchar_t buffer[32] = {};
	_snwprintf_s(buffer, _TRUNCATE, L"%04u-%02u-%02u_%02u-%02u-%02u", stamp.wYear,
	             stamp.wMonth, stamp.wDay, stamp.wHour, stamp.wMinute,
	             stamp.wSecond);
	return buffer;
}

std::wstring ExeLogPath(wchar_t const *name) {
	wchar_t exe[MAX_PATH] = {};
	DWORD const length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
	std::wstring path(exe, length);
	std::size_t const slash = path.find_last_of(L"\\/");
	return (slash == std::wstring::npos ? std::wstring()
	                                    : path.substr(0, slash + 1)) +
	       name;
}

void WriteLogUnlocked(char const *message) {
	if (g_LogClosed) {
		return;
	}
	if (!g_LogFile) {
		std::wstring const path = ExeLogPath(L"plugin_log.txt");
		ArchiveExistingLog(path.c_str());
		g_LogFile = _wfopen(path.c_str(), L"a");
		if (g_LogFile) {
			std::string const banner = GetInstanceBanner();
			fwrite(banner.data(), 1, banner.size(), g_LogFile);
		}
	}
	if (g_LogFile) {
		fputs(message, g_LogFile);
		fflush(g_LogFile);
	}
}

}  // namespace

void ArchiveExistingLog(wchar_t const *path) {
	if (!path || !*path) {
		return;
	}
	DWORD const attributes = GetFileAttributesW(path);
	if (attributes == INVALID_FILE_ATTRIBUTES ||
	    (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
		return;
	}

	std::wstring const full(path);
	std::size_t const slash = full.find_last_of(L"\\/");
	std::wstring const directory =
	    slash == std::wstring::npos ? std::wstring() : full.substr(0, slash + 1);
	std::wstring const file =
	    slash == std::wstring::npos ? full : full.substr(slash + 1);
	std::size_t const dot = file.find_last_of(L'.');
	std::wstring const stem =
	    dot == std::wstring::npos ? file : file.substr(0, dot);
	std::wstring const extension =
	    dot == std::wstring::npos ? std::wstring() : file.substr(dot);

	std::wstring const archive = directory + L"Logs";
	CreateDirectoryW(archive.c_str(), nullptr);

	std::wstring const stamp = FormatArchiveStamp(path);
	std::wstring const base = archive + L"\\" + stem + L"-" + stamp;
	std::wstring target = base + extension;
	for (int suffix = 1;
	     GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES &&
	     suffix < 1000;
	     ++suffix) {
		target = base;
		target += L"-";
		target += std::to_wstring(suffix);
		target += extension;
	}
	MoveFileW(path, target.c_str());
}

void Log(char const *message) {
	if (!message) {
		return;
	}
	std::lock_guard<std::mutex> lock(g_LogFileMutex);
	WriteLogUnlocked(message);
}

void CloseLogFile() {
	std::lock_guard<std::mutex> lock(g_LogFileMutex);
	g_LogClosed = true;
	if (g_LogFile) {
		fclose(g_LogFile);
		g_LogFile = nullptr;
	}
}

void FlushLogFileIfFree() {
	std::unique_lock<std::mutex> lock(g_LogFileMutex, std::try_to_lock);
	if (lock.owns_lock() && g_LogFile) {
		fflush(g_LogFile);
	}
}

void LogFatalIfFree(char const *message) {
	if (!message) {
		return;
	}
	std::unique_lock<std::mutex> lock(g_LogFileMutex, std::try_to_lock);
	if (!lock.owns_lock()) {
		return;
	}
	WriteLogUnlocked(message);
}

void LogTagFile(char const *text) {
	if (!text) {
		return;
	}
	std::lock_guard<std::mutex> lock(g_TagLogMutex);
	if (g_TagLogClosed) {
		return;
	}
	if (!g_TagLogFile) {
		std::wstring const path = ExeLogPath(L"neuro_tag_log.txt");
		ArchiveExistingLog(path.c_str());
		g_TagLogFile = _wfopen(path.c_str(), L"a");
		if (g_TagLogFile) {
			std::string const banner = GetInstanceBanner();
			fwrite(banner.data(), 1, banner.size(), g_TagLogFile);
		}
	}
	if (g_TagLogFile) {
		fwrite(text, 1, std::strlen(text), g_TagLogFile);
		fflush(g_TagLogFile);
	}
}

void CloseTagLogFile() {
	std::lock_guard<std::mutex> lock(g_TagLogMutex);
	g_TagLogClosed = true;
	if (g_TagLogFile) {
		fclose(g_TagLogFile);
		g_TagLogFile = nullptr;
	}
}

#endif
