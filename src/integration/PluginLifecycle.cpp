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
#include "ScreenNotebook.h"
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
std::atomic<bool> g_AssetTablesReady(false);
std::thread g_InitThread;
std::atomic<bool> g_WorkerShutdownStarted(false);
std::atomic<bool> g_ShutdownStarted(false);

std::terminate_handler g_PreviousTerminate = nullptr;
LPTOP_LEVEL_EXCEPTION_FILTER g_PreviousExceptionFilter = nullptr;
bool g_FatalHandlersInstalled = false;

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
	if (g_FatalHandlersInstalled) {
		return;
	}
	g_FatalHandlersInstalled = true;
	g_PreviousTerminate = std::set_terminate(OnTerminate);
	g_PreviousExceptionFilter = SetUnhandledExceptionFilter(OnUnhandledException);
}

void UninstallFatalHandlers() {
	if (!g_FatalHandlersInstalled) {
		return;
	}
	g_FatalHandlersInstalled = false;
	std::set_terminate(g_PreviousTerminate);
	SetUnhandledExceptionFilter(g_PreviousExceptionFilter);
	g_PreviousTerminate = nullptr;
	g_PreviousExceptionFilter = nullptr;
}

// Loads TSV tables off the main thread; all TJS2 mutations run later on the
// main thread inside MainThreadInitStep.
void DeferredAssetLoadThread() {
	Log("Deferred asset load thread started...\n");
	LoadAssetTables();
	g_AssetTablesReady.store(true, std::memory_order_release);
	g_InitThreadRunning.store(false, std::memory_order_release);
}

bool MainThreadInitStep() {
	if (g_InitThreadStopRequested.load(std::memory_order_acquire)) {
		return true;
	}
	if (!g_AssetTablesReady.load(std::memory_order_acquire)) {
		return false;
	}
	TryInitTJS();
	if (!IsTJSReady()) {
		return false;
	}

	Log("Main-thread TJS init: SUCCESS\n");
	InitializeTJSExecutor();
	RegisterTJSBindings();
	InitializeActionRouter();

	ExecuteTJSAsync(L"Neuro.execFile('neuro-assets/install/context_hook.tjs', 1)",
	                TJSExecMode::Expression);
	ExecuteTJSAsync(
	    L"Neuro.execFile('neuro-assets/install/choice_highlight.tjs', 1)",
	    TJSExecMode::Expression);
	ExecuteTJSAsync(L"Neuro.execFile('neuro-assets/install/collectors.tjs', 1)",
	                TJSExecMode::Expression);

	TitleOverlay::Install();
	NeuroAutoConnect();
	return true;
}

void StartDeferredAssetLoad() {
	if (g_InitThreadRunning.exchange(true, std::memory_order_acq_rel)) {
		return;
	}
	if (g_InitThread.joinable()) {
		g_InitThread.join();
	}
	g_InitThreadStopRequested.store(false, std::memory_order_release);
	g_AssetTablesReady.store(false, std::memory_order_release);
	g_InitThread = std::thread(
	    [] { RunThreadGuarded("asset load", DeferredAssetLoadThread); });
}

void StopDeferredAssetLoad() {
	g_InitThreadStopRequested.store(true, std::memory_order_release);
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
	g_WorkerShutdownStarted.store(false, std::memory_order_release);
	g_ShutdownStarted.store(false, std::memory_order_release);
	ReleaseSRWLockExclusive(&g_LifecycleLock);

	Log("\n\n=== V2Link called ===\n");
	InstallFatalHandlers();
	StartDeferredAssetLoad();
	SetMainThreadInitCallback(MainThreadInitStep);
	if (!InitializeTJSContinuousEventHook()) {
		Log("ERROR: TJS continuous event hook registration failed\n");
	}
	return S_OK;
}

void ShutdownPluginWorkers() {
	SetMainThreadInitCallback(nullptr);
	BeginTJSExecutorShutdown();
	if (g_WorkerShutdownStarted.exchange(true, std::memory_order_acq_rel)) {
		return;
	}

	Log("Plugin worker shutdown started\n");
	ShutdownActionRouter();
	StopAcceptingTJSCalls();
	StopDeferredAssetLoad();
	ScreenNotebook::Shutdown();
	NeuroDisconnect();
}

void ShutdownPluginLifecycle() {
	if (g_ShutdownStarted.exchange(true, std::memory_order_acq_rel)) {
		return;
	}

	Log("Plugin lifecycle shutdown started\n");
	ShutdownPluginWorkers();

	UnregisterTJSBindings();
	ShutdownTJSExecutor();
	UnmountAssetMedia();
	UninstallFatalHandlers();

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
