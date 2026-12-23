#include "PluginLifecycle.h"

#include <atomic>
#include <cstdio>  // IWYU pragma: keep -- declares sprintf_s
#include <exception>
#include <string>
#include <thread>

#include "ActionRouter.h"
#include "AssetMedia.h"
#include "Logging.h"
#include "NeuroClient.h"
#include "SelfLink.h"
#include "TJSBindings.h"
#include "TJSExecutor.h"
#include "ThreadGuard.h"
#include "TitleOverlay.h"

#pragma warning(push)
#pragma warning(disable : 26495)  // Uninitialized member variable (tp_stub)
#include "tp_stub.h"
#pragma warning(pop)

namespace {

SRWLOCK g_LifecycleLock = SRWLOCK_INIT;
bool g_Linked = false;
iTVPFunctionExporter *g_Exporter = nullptr;

std::atomic<bool> g_InitThreadRunning(false);
std::atomic<bool> g_InitThreadStopRequested(false);
std::thread g_InitThread;
std::atomic<bool> g_WorkerShutdownStarted(false);
std::atomic<bool> g_ShutdownStarted(false);

LPTOP_LEVEL_EXCEPTION_FILTER g_PreviousExceptionFilter = nullptr;

void OnTerminate() {
	std::string detail = "no exception in flight";
	if (std::exception_ptr const current = std::current_exception()) {
		try {
			std::rethrow_exception(current);
		} catch (std::exception const &error) {
			detail = std::string("std::exception: ") + error.what();
		} catch (...) {
			detail = "a non-standard exception";
		}
	}
	LogFatalIfFree(("[Fatal] terminate called -- " + detail + "\n").c_str());
	// Avoid abort(), which raises a modal CRT dialog on a non-responsive window.
	TerminateProcess(GetCurrentProcess(), 0xC0000409);
}

LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS *info) {
	char line[192] = {};
	if (info && info->ExceptionRecord) {
		sprintf_s(line, "[Fatal] unhandled exception 0x%08lX at 0x%p\n",
		          info->ExceptionRecord->ExceptionCode,
		          info->ExceptionRecord->ExceptionAddress);
	} else {
		sprintf_s(line, "[Fatal] unhandled exception, no record\n");
	}
	LogFatalIfFree(line);
	return g_PreviousExceptionFilter ? g_PreviousExceptionFilter(info)
	                                 : EXCEPTION_CONTINUE_SEARCH;
}

void InstallFatalHandlers() {
	static bool installed = false;
	if (installed) {
		return;
	}
	installed = true;
	std::set_terminate(OnTerminate);
	g_PreviousExceptionFilter = SetUnhandledExceptionFilter(OnUnhandledException);
}

void DeferredTJSInitThread() {
	Log("Deferred TJS init thread started...\n");
	// Load data tables off the main thread before hooks start reading them.
	LoadAssetTables();

	constexpr int kMaxAttempts = 100;
	constexpr int kIntervalMs = 100;
	for (int i = 0; i < kMaxAttempts; ++i) {
		Sleep(kIntervalMs);
		if (g_InitThreadStopRequested.load()) {
			break;
		}
		TryInitTJS();
		if (IsTJSReady()) {
			break;
		}
	}

	if (!g_InitThreadStopRequested.load() && IsTJSReady()) {
		Log("Deferred TJS init: SUCCESS\n");
		InitializeTJSExecutor();
		RegisterTJSBindings();
		InitializeActionRouter();

		ExecuteTJSAsync(
		    L"Neuro.execFile('neuro-assets/install/context_hook.tjs', 1)",
		    TJSExecMode::Expression);
		ExecuteTJSAsync(
		    L"Neuro.execFile('neuro-assets/install/choice_highlight.tjs', 1)",
		    TJSExecMode::Expression);
		ExecuteTJSAsync(L"Neuro.execFile('neuro-assets/install/collectors.tjs', 1)",
		                TJSExecMode::Expression);

		TitleOverlay::Install();
		NeuroAutoConnect();
	} else {
		Log("Deferred TJS init: TIMEOUT (TJS not ready after 10s)\n");
	}

	g_InitThreadRunning.store(false);
}

void StartDeferredTJSInit() {
	if (g_InitThreadRunning.exchange(true)) {
		return;
	}
	if (g_InitThread.joinable()) {
		g_InitThread.join();
	}
	g_InitThreadStopRequested.store(false);
	g_InitThread = std::thread(
	    [] { RunThreadGuarded("deferred init", DeferredTJSInitThread); });
}

void StopDeferredTJSInit() {
	g_InitThreadStopRequested.store(true);
	if (g_InitThread.joinable()) {
		g_InitThread.join();
	}
}

}  // namespace

iTVPFunctionExporter *PluginFunctionExporter() {
	return g_Exporter;
}

extern "C" __declspec(dllexport) bool __cdecl InitPlugin() {
	iTVPFunctionExporter *const exporter = WaitForExporterInit(10000);
	if (!exporter) {
		return false;
	}
	return SUCCEEDED(V2Link(exporter));
}

extern "C" __declspec(dllexport) HRESULT __stdcall V2Link(
    iTVPFunctionExporter *exporter) {
	if (!exporter) {
		return E_INVALIDARG;
	}

	AcquireSRWLockExclusive(&g_LifecycleLock);
	if (g_Linked) {
		HRESULT const result = exporter == g_Exporter ? S_FALSE : E_UNEXPECTED;
		ReleaseSRWLockExclusive(&g_LifecycleLock);
		return result;
	}
	if (!TVPInitImportStub(exporter)) {
		ReleaseSRWLockExclusive(&g_LifecycleLock);
		return E_FAIL;
	}
	g_Exporter = exporter;
	g_Linked = true;
	ReleaseSRWLockExclusive(&g_LifecycleLock);

	Log("\n\n=== V2Link called ===\n");
	InstallFatalHandlers();
	if (!InitializeTJSContinuousEventHook()) {
		Log("ERROR: TJS continuous event hook registration failed\n");
	}
	StartDeferredTJSInit();
	return S_OK;
}

void ShutdownPluginWorkers() {
	BeginTJSExecutorShutdown();
	if (g_WorkerShutdownStarted.exchange(true)) {
		return;
	}

	Log("Plugin worker shutdown started\n");
	ShutdownActionRouter();
	StopAcceptingTJSCalls();
	StopDeferredTJSInit();
	NeuroDisconnect();
}

void ShutdownPluginLifecycle() {
	if (g_ShutdownStarted.exchange(true)) {
		return;
	}

	Log("Plugin lifecycle shutdown started\n");
	ShutdownPluginWorkers();

	UnregisterTJSBindings();
	ShutdownTJSExecutor();
	UnmountAssetMedia();

	AcquireSRWLockExclusive(&g_LifecycleLock);
	if (g_Linked) {
		TVPUninitImportStub();
		g_Exporter = nullptr;
		g_Linked = false;
	}
	ReleaseSRWLockExclusive(&g_LifecycleLock);

	Log("Cleanup complete\n");
	CloseTagLogFile();
	CloseLogFile();
}

extern "C" __declspec(dllexport) HRESULT __stdcall V2Unlink() {
	Log("V2Unlink called - cleaning up\n");
	ShutdownPluginLifecycle();
	return S_OK;
}
