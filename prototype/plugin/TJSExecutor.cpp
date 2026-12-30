#include "TJSExecutor.h"

#include <atomic>
#include <cstdio>
#include <cwctype>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

#pragma warning(push)
#pragma warning(disable : 26495)
#include "tp_stub.h"
#pragma warning(pop)

#include "ActionTiming.h"
#include "Logging.h"
#include "UtfConversion.h"

static std::atomic<bool> g_TJSReady(false);
static iTJSDispatch2 *g_ScriptDispatch = nullptr;
static std::atomic<bool> g_AcceptTJSCalls(false);
static std::atomic<bool> g_BlockNextTJSSyncCall(false);
static std::atomic<bool> g_HoldTJSSyncCallsForStressTest(false);
static std::atomic<bool> g_TJSContinuousEventHookRegistered(false);
static std::atomic<unsigned long long> g_TJSContinuousCallbackCount(0);
static std::atomic<tjs_uint64> g_TJSLastContinuousTick(0);
static DWORD g_TJSContinuousHookThreadId = 0;

struct TJSSyncCallData {
	std::wstring code;
	// The answer as plain text, converted on the game's main thread before the
	// waiting thread is woken. Not a tTJSVariant: that would be an engine object
	// constructed on one thread, filled on another and destroyed back on the
	// first, and those are reference-counted over a string pool shared with the
	// engine and locked by nothing.
	std::string resultUtf8;
	std::string resultType;
	// Why the call did not run, as plain text, when the engine said.
	std::string resultError;
	HANDLE completedEvent;
	std::atomic<bool> cancelled;
	bool executed;
	// Resolved on the caller's thread so the game thread does not re-derive it.
	bool useScriptApi;

	TJSSyncCallData()
	    : completedEvent(CreateEvent(nullptr, FALSE, FALSE, nullptr)),
	      cancelled(false),
	      executed(false),
	      useScriptApi(false) { }

	~TJSSyncCallData() {
		if (completedEvent) {
			CloseHandle(completedEvent);
			completedEvent = nullptr;
		}
	}

	// Non-copyable, movable only via shared_ptr to prevent handle double-close.
	TJSSyncCallData(TJSSyncCallData const &) = delete;
	TJSSyncCallData &operator=(TJSSyncCallData const &) = delete;
};

static std::mutex g_TJSSyncCallsMutex;
static std::unordered_map<UINT_PTR, std::shared_ptr<TJSSyncCallData>>
    g_TJSSyncCalls;
static std::atomic<UINT_PTR> g_NextTJSSyncCallId(1);
struct TJSAsyncCall {
	std::wstring code;
	bool useScriptApi;
};

static std::mutex g_TJSAsyncCallsMutex;
static std::unordered_map<UINT_PTR, TJSAsyncCall> g_TJSAsyncCalls;
static std::deque<UINT_PTR> g_TJSAsyncCallOrder;
static std::atomic<UINT_PTR> g_NextTJSAsyncCallId(1);
constexpr size_t kMaxTJSAsyncCalls = 256;
static std::atomic<unsigned long long> g_TJSAsyncExecutedCount(0);
static std::atomic<unsigned long long> g_TJSAsyncDroppedCount(0);
// How often upkeep found the engine mid-tag and stood aside. Counted because a
// guard that never fires looks exactly like a guard that works.
static std::atomic<unsigned long long> g_TJSUpkeepSkippedCount(0);
// Sync calls that were already on the main thread and ran without queueing.
static std::atomic<unsigned long long> g_TJSInlineMainThreadCount(0);

static void ExecuteTJSAsyncCall(TJSAsyncCall const &call);
static void ExecuteTJSSyncCall(std::shared_ptr<TJSSyncCallData> const &data);
static bool TakeNextTJSAsyncCall(TJSAsyncCall &call);
static std::shared_ptr<TJSSyncCallData> TakeNextTJSSyncCall();
static bool RunGuarded(std::wstring const &code,
                       tTJSVariant *result,
                       bool useScriptApi,
                       std::string &error);

static std::atomic<unsigned long long> g_TJSSyncExecutedCount(0);
static std::deque<UINT_PTR> g_TJSSyncCallOrder;
// Set while the continuous hook is draining the queue, so a nested call of the
// hook can tell and step aside. Main thread only.
static bool g_DrainingTJSQueue = false;
// How often that happened. Zero says the nesting never occurs; anything else
// says it does, and how much of the traffic it was.
static std::atomic<unsigned long long> g_TJSDrainReentryCount(0);
// Callbacks that arrived while the engine was breathing: pumping messages from
// inside a long operation, which is where a nested call of this hook comes
// from.
static std::atomic<unsigned long long> g_TJSBreathingCallbackCount(0);

unsigned long long TJSBreathingCallbackCount() {
	return g_TJSBreathingCallbackCount.load(std::memory_order_relaxed);
}

class TJSContinuousEventHook final : public tTVPContinuousEventCallbackIntf {
 public:
	void TJS_INTF_METHOD OnContinuousCallback(tjs_uint64 tick) override {
		unsigned long long const count =
		    g_TJSContinuousCallbackCount.fetch_add(1, std::memory_order_relaxed) +
		    1;
		g_TJSLastContinuousTick.store(tick, std::memory_order_relaxed);
		if (TVPGetBreathing()) {
			g_TJSBreathingCallbackCount.fetch_add(1, std::memory_order_relaxed);
		}

		// One drain at a time. A queued call runs TJS, TJS can reach code that
		// pumps messages, and the engine calls this hook from that pump -- so a
		// drain could start inside a drain, take eight more calls, and do it
		// again. With a full queue that nests until the main thread stops coming
		// back: found as a hang whose stack was the same seven interpreter frames
		// repeating, under load from several outside callers.
		//
		// Only the main thread reaches this, so a plain flag is enough; it exists
		// to stop nesting, not to arbitrate between threads.
		if (g_DrainingTJSQueue) {
			g_TJSDrainReentryCount.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		g_DrainingTJSQueue = true;
		struct DrainGuard {
			~DrainGuard() { g_DrainingTJSQueue = false; }
		} drainGuard;

		// Process sync calls first: they block callers.
		constexpr int kMaxSyncPerCallback = 8;
		for (int processed = 0; processed < kMaxSyncPerCallback; ++processed) {
			auto syncData = TakeNextTJSSyncCall();
			if (!syncData) {
				break;
			}
			ExecuteTJSSyncCall(syncData);
			g_TJSSyncExecutedCount.fetch_add(1, std::memory_order_relaxed);
		}

		// Then async calls.
		constexpr int kMaxAsyncPerCallback = 32;
		for (int processed = 0; processed < kMaxAsyncPerCallback; ++processed) {
			TJSAsyncCall call;
			if (!TakeNextTJSAsyncCall(call)) {
				break;
			}
			ExecuteTJSAsyncCall(call);
			g_TJSAsyncExecutedCount.fetch_add(1, std::memory_order_relaxed);
		}

		// Periodic upkeep: action registration and exit hook retry.
		// Run only when outside tag processing to avoid race conditions.
		// Check every ~10 callbacks (~6 times/second at 60fps).
		if (count % 10 == 0) {
			// Upkeep runs several times a second, so a failure that repeats is
			// logged once, and again only when its text changes. Main thread only.
			static std::string lastUpkeepError;
			std::string error;
			try {
				// Re-attach the tag hook first if the game has moved to another
				// conductor. Without that the flag below can be raised by a
				// conductor whose matching clear never runs, and upkeep stops for
				// as long as that screen is open.
				tTJSVariant insideTag;
				if (RunGuarded(
				        L"(function(){ if (typeof global.__neuroEnsureTagHook == "
				        L"'Object') global.__neuroEnsureTagHook();"
				        L"return global.__neuroInsideTag === true; })()",
				        &insideTag, false, error)) {
					if (!(tTVInteger)insideTag) {
						// Safe to run upkeep: not inside tag processing.
						tTJSVariant upkeepResult;
						RunGuarded(L"Neuro.prototypeUpkeep()", &upkeepResult, false, error);
					} else {
						g_TJSUpkeepSkippedCount.fetch_add(1, std::memory_order_relaxed);
					}
				}
			} catch (...) {
				// Only reached with the engine catch off: the throw left no text.
				error = "threw an exception";
			}
			if (error != lastUpkeepError) {
				if (!error.empty()) {
					Log(("[Upkeep] TJS error: " + error + "\n").c_str());
				} else {
					Log("[Upkeep] recovered\n");
				}
				lastUpkeepError = error;
			}
		}

		if (count == 1 || count % 300 == 0) {
			char message[256];
			sprintf_s(message,
			          "[TJS continuous] callbacks=%llu sync=%llu async=%llu "
			          "dropped=%llu upkeepSkipped=%llu reentry=%llu breathing=%llu "
			          "tick=%llu thread=%lu\n",
			          count, g_TJSSyncExecutedCount.load(std::memory_order_relaxed),
			          g_TJSAsyncExecutedCount.load(std::memory_order_relaxed),
			          g_TJSAsyncDroppedCount.load(std::memory_order_relaxed),
			          g_TJSUpkeepSkippedCount.load(std::memory_order_relaxed),
			          g_TJSDrainReentryCount.load(std::memory_order_relaxed),
			          g_TJSBreathingCallbackCount.load(std::memory_order_relaxed),
			          static_cast<unsigned long long>(tick),
			          static_cast<unsigned long>(GetCurrentThreadId()));
			Log(message);
		}
	}
};

static TJSContinuousEventHook g_TJSContinuousEventHook;

static bool TakeNextTJSAsyncCall(TJSAsyncCall &call) {
	std::lock_guard<std::mutex> lock(g_TJSAsyncCallsMutex);
	while (!g_TJSAsyncCallOrder.empty()) {
		UINT_PTR const id = g_TJSAsyncCallOrder.front();
		g_TJSAsyncCallOrder.pop_front();
		auto it = g_TJSAsyncCalls.find(id);
		if (it == g_TJSAsyncCalls.end()) {
			continue;
		}
		call = std::move(it->second);
		g_TJSAsyncCalls.erase(it);
		return true;
	}
	return false;
}

static void CancelTJSAsyncCalls() {
	std::lock_guard<std::mutex> lock(g_TJSAsyncCallsMutex);
	g_TJSAsyncCalls.clear();
	g_TJSAsyncCallOrder.clear();
}

static std::shared_ptr<TJSSyncCallData> TakeTJSSyncCall(UINT_PTR id) {
	std::lock_guard<std::mutex> lock(g_TJSSyncCallsMutex);
	auto it = g_TJSSyncCalls.find(id);
	if (it == g_TJSSyncCalls.end()) {
		return nullptr;
	}
	auto call = std::move(it->second);
	g_TJSSyncCalls.erase(it);
	return call;
}

static std::shared_ptr<TJSSyncCallData> TakeNextTJSSyncCall() {
	std::lock_guard<std::mutex> lock(g_TJSSyncCallsMutex);
	while (!g_TJSSyncCallOrder.empty()) {
		UINT_PTR const id = g_TJSSyncCallOrder.front();
		g_TJSSyncCallOrder.pop_front();
		auto it = g_TJSSyncCalls.find(id);
		if (it == g_TJSSyncCalls.end()) {
			continue;
		}
		// Erase on take so CancelTJSSyncCalls cannot signal a call that is
		// already running on the main thread; the caller's shared_ptr keeps it
		// alive until ExecuteTJSSync finishes waiting.
		std::shared_ptr<TJSSyncCallData> call = std::move(it->second);
		g_TJSSyncCalls.erase(it);
		return call;
	}
	return nullptr;
}

static void CancelTJSSyncCalls() {
	std::unordered_map<UINT_PTR, std::shared_ptr<TJSSyncCallData>> calls;
	{
		std::lock_guard<std::mutex> lock(g_TJSSyncCallsMutex);
		calls.swap(g_TJSSyncCalls);
		g_TJSSyncCallOrder.clear();
	}
	// Mark cancelled and signal: this unblocks waiting threads that have not yet
	// been picked up by the callback. Requests already taken by the callback are
	// not in the map, so they won't be signaled here; the continuous hook's own
	// removal will ensure the callback stops being invoked.
	for (auto const &entry : calls) {
		entry.second->cancelled.store(true, std::memory_order_release);
		if (entry.second->completedEvent) {
			SetEvent(entry.second->completedEvent);
		}
	}
}

bool IsMainThread() {
	return GetCurrentThreadId() == g_TJSContinuousHookThreadId;
}

// The single place that hands code to the engine. TJS exposes two entry points
// with different grammars, and picking the wrong one is a syntax error rather
// than a soft failure, so the choice is resolved once by the caller and simply
// applied here. Must run on the game main thread.
static void RunThroughEngine(std::wstring const &code,
                             tTJSVariant *result,
                             bool useScriptApi) {
	if (useScriptApi) {
		TVPExecuteScript(ttstr(code.c_str()), result);
	} else {
		TVPExecuteExpression(ttstr(code.c_str()), result);
	}
}

// Whether a throw is caught by the engine's own TVPDoTryBlock. The engine then
// catches inside its own module and hands back the error's type and text; with
// it off, only the C++ catch around the call remains, and that catch learns
// nothing but that something was thrown.
static std::atomic<bool> g_EngineCatch(true);

void SetEngineCatchEnabled(bool on) {
	g_EngineCatch.store(on, std::memory_order_relaxed);
}

bool EngineCatchEnabled() {
	return g_EngineCatch.load(std::memory_order_relaxed);
}

namespace {

struct GuardedRun {
	std::wstring const *code;
	tTJSVariant *result;
	bool useScriptApi;
	bool failed;
	std::string error;
};

void TJS_USERENTRY GuardedTry(void *data) {
	auto *run = static_cast<GuardedRun *>(data);
	RunThroughEngine(*run->code, run->result, run->useScriptApi);
}

bool TJS_USERENTRY GuardedCatch(void *data, tTVPExceptionDesc const &desc) {
	auto *run = static_cast<GuardedRun *>(data);
	run->failed = true;
	ttstr const text = desc.type + TJS_W(": ") + desc.message;
	Utf16ToUtf8(text.c_str(), text.GetLen(), run->error);
	// False swallows the exception here; true would rethrow it past us.
	return false;
}

}  // namespace

// Runs the code, and on a throw returns false with the error described in
// `error`. With the engine catch off a throw propagates, as it always did, to
// the caller's own catch.
static bool RunGuarded(std::wstring const &code,
                       tTJSVariant *result,
                       bool useScriptApi,
                       std::string &error) {
	if (!g_EngineCatch.load(std::memory_order_relaxed)) {
		RunThroughEngine(code, result, useScriptApi);
		return true;
	}
	GuardedRun run{&code, result, useScriptApi, false, std::string()};
	TVPDoTryBlock(GuardedTry, GuardedCatch, nullptr, &run);
	if (run.failed) {
		error = run.error;
		return false;
	}
	return true;
}

static void ExecuteTJSAsyncCall(TJSAsyncCall const &call) {
	if (call.code.empty() || !g_TJSReady.load(std::memory_order_acquire)) {
		return;
	}

	tTJSVariant dummy;
	try {
		std::string error;
		if (!RunGuarded(call.code, &dummy, call.useScriptApi, error)) {
			Log(("  [ExecuteTJSAsync] TJS error: " + error + "\n").c_str());
		}
	} catch (...) {
		Log("  [ExecuteTJSAsync] TJS execution threw an exception: ");
		std::string utf8Code;
		if (Utf16ToUtf8(call.code.c_str(), call.code.size(), utf8Code)) {
			Log(utf8Code.c_str());
		}
		Log("\n");
	}
}

// Engine variant to plain UTF-8. Must run on the game's main thread: building a
// ttstr from a variant touches the engine's string pool.
static char const *VariantTypeName(tTJSVariant const &value) {
	switch (value.Type()) {
		case tvtVoid:
			return "Void";
		case tvtObject:
			return "Object";
		case tvtString:
			return "String";
		case tvtInteger:
			return "Integer";
		case tvtReal:
			return "Real";
		case tvtOctet:
			return "Octet";
		default:
			return "Unknown";
	}
}

static void VariantToUtf8(tTJSVariant const &value, std::string &out) {
	out.clear();
	try {
		ttstr const text(value);
		if (text.GetLen() > 0) {
			Utf16ToUtf8(text.c_str(), text.GetLen(), out);
		}
	} catch (...) {  // NOLINT(bugprone-empty-catch)
		// A variant that will not become a string is an empty answer, not a
		// failure of the call: the caller already knows whether it executed.
	}
}

static void ExecuteTJSSyncCall(std::shared_ptr<TJSSyncCallData> const &data) {
	if (!data) {
		return;
	}

	try {
		if (!data->cancelled.load(std::memory_order_acquire) &&
		    !data->code.empty() && g_TJSReady.load(std::memory_order_acquire)) {
			// The variant and the string built from it live and die inside this
			// scope, on this thread, which is the game's own.
			tTJSVariant result;
			std::string error;
			if (RunGuarded(data->code, &result, data->useScriptApi, error)) {
				VariantToUtf8(result, data->resultUtf8);
				data->resultType = VariantTypeName(result);
				data->executed = true;
			} else {
				Log(("  [ExecuteTJSSync] TJS error: " + error + "\n").c_str());
				data->resultError = error;
			}
		}
	} catch (...) {
		Log("  [ExecuteTJSSync] TJS execution threw an exception\n");
		data->resultError = "TJS execution threw an exception";
	}
	SetEvent(data->completedEvent);
}

// Defined below, next to the top-level separator scan it builds on.
static bool ResolveUseScriptApi(std::wstring const &code, TJSExecMode mode);

void StopAcceptingTJSCalls() {
	g_AcceptTJSCalls.store(false, std::memory_order_release);
	g_HoldTJSSyncCallsForStressTest.store(false, std::memory_order_release);
	CancelTJSAsyncCalls();
	CancelTJSSyncCalls();
}

void BlockNextTJSSyncCallForStressTest() {
	g_BlockNextTJSSyncCall.store(true, std::memory_order_release);
}

void HoldTJSSyncCallsForStressTest() {
	g_HoldTJSSyncCallsForStressTest.store(true, std::memory_order_release);
}

bool InitializeTJSExecutor() {
	// TJS executor initialization is now handled entirely by the continuous event
	// hook; this function remains as a no-op for API compatibility.
	return true;
}

bool InitializeTJSContinuousEventHook() {
	if (g_TJSContinuousEventHookRegistered.exchange(true,
	                                                std::memory_order_acq_rel)) {
		return true;
	}
	g_TJSContinuousHookThreadId = GetCurrentThreadId();
	g_TJSContinuousCallbackCount.store(0, std::memory_order_relaxed);
	g_TJSLastContinuousTick.store(0, std::memory_order_relaxed);
	g_TJSAsyncExecutedCount.store(0, std::memory_order_relaxed);
	g_TJSAsyncDroppedCount.store(0, std::memory_order_relaxed);
	g_TJSSyncExecutedCount.store(0, std::memory_order_relaxed);
	TVPAddContinuousEventHook(&g_TJSContinuousEventHook);
	g_AcceptTJSCalls.store(true, std::memory_order_release);
	char message[128];
	sprintf_s(message,
	          "TJS continuous event hook registered (async+sync queue), "
	          "registration thread=%lu\n",
	          static_cast<unsigned long>(g_TJSContinuousHookThreadId));
	Log(message);
	return true;
}

constexpr DWORD kShutdownCheckMs = 50;
std::atomic<bool> g_TJSShuttingDown(false);

void BeginTJSExecutorShutdown() {
	g_TJSShuttingDown.store(true, std::memory_order_release);
}

void ShutdownTJSExecutor() {
	StopAcceptingTJSCalls();
	if (g_TJSContinuousEventHookRegistered.exchange(false,
	                                                std::memory_order_acq_rel)) {
		TVPRemoveContinuousEventHook(&g_TJSContinuousEventHook);
		Log("TJS continuous event hook removed\n");
	}
	if (g_ScriptDispatch) {
		g_ScriptDispatch->Release();
		g_ScriptDispatch = nullptr;
	}
	g_TJSReady.store(false);
}

void ExecuteTJSAsync(wchar_t const *code, TJSExecMode mode) {
	if (!g_AcceptTJSCalls.load(std::memory_order_acquire) || !code || !*code) {
		return;
	}

	TJSAsyncCall call;
	call.useScriptApi = ResolveUseScriptApi(code, mode);
	call.code = code;

	UINT_PTR callId;
	{
		std::lock_guard<std::mutex> lock(g_TJSAsyncCallsMutex);
		if (!g_AcceptTJSCalls.load(std::memory_order_acquire)) {
			return;
		}
		if (g_TJSAsyncCalls.size() >= kMaxTJSAsyncCalls) {
			g_TJSAsyncDroppedCount.fetch_add(1, std::memory_order_relaxed);
			Log("  [ExecuteTJSAsync] Queue full; dropping request\n");
			return;
		}
		do {
			callId = g_NextTJSAsyncCallId.fetch_add(1, std::memory_order_relaxed);
		} while (callId == 0 ||
		         g_TJSAsyncCalls.find(callId) != g_TJSAsyncCalls.end());
		g_TJSAsyncCalls.emplace(callId, std::move(call));
		g_TJSAsyncCallOrder.push_back(callId);
	}
}

// Returns true when the code contains a top-level statement separator, i.e. a
// ';' or newline that is not inside a string literal, comment, or balanced
// bracket pair. Statements must then run in a function body; the expression
// wrapper `return (CODE)` is a syntax error for them.
static bool HasTopLevelSeparator(std::wstring const &code) {
	int depth = 0;
	bool inSingle = false;
	bool inDouble = false;
	bool inLineComment = false;
	bool inBlockComment = false;
	for (size_t i = 0; i < code.size(); ++i) {
		wchar_t const c = code[i];
		if (inLineComment) {
			if (c == L'\n') {
				inLineComment = false;
			}
			continue;
		}
		if (inBlockComment) {
			if (c == L'*' && i + 1 < code.size() && code[i + 1] == L'/') {
				inBlockComment = false;
				++i;
			}
			continue;
		}
		if (inSingle) {
			if (c == L'\\' && i + 1 < code.size()) {
				++i;
			} else if (c == L'\'') {
				inSingle = false;
			}
			continue;
		}
		if (inDouble) {
			if (c == L'\\' && i + 1 < code.size()) {
				++i;
			} else if (c == L'"') {
				inDouble = false;
			}
			continue;
		}
		if (c == L'\'' && (i == 0 || code[i - 1] != L'\\')) {
			inSingle = true;
			continue;
		}
		if (c == L'"' && (i == 0 || code[i - 1] != L'\\')) {
			inDouble = true;
			continue;
		}
		if (c == L'/' && i + 1 < code.size() && code[i + 1] == L'/') {
			inLineComment = true;
			++i;
			continue;
		}
		if (c == L'/' && i + 1 < code.size() && code[i + 1] == L'*') {
			inBlockComment = true;
			++i;
			continue;
		}
		switch (c) {
			case L'(':
			case L'[':
			case L'{':
				++depth;
				break;
			case L')':
			case L']':
			case L'}':
				--depth;
				break;
			case L';':
			case L'\n':
				if (depth == 0) {
					return true;
				}
				break;
			default:
				break;
		}
	}
	return false;
}

// Returns true when the first real token is a keyword that can only begin a
// statement. This closes the blind spot in the separator scan: a snippet that
// is one `if (...) { ... }` block keeps every ';' and newline inside the
// braces, so the scan sees no top-level separator and would pick the expression
// branch, where a statement is a syntax error.
static bool StartsWithStatementKeyword(std::wstring const &code) {
	size_t i = 0;
	while (i < code.size()) {
		wchar_t const c = code[i];
		if (iswspace(c)) {
			++i;
			continue;
		}
		if (c == L'/' && i + 1 < code.size() && code[i + 1] == L'/') {
			i += 2;
			while (i < code.size() && code[i] != L'\n') {
				++i;
			}
			continue;
		}
		if (c == L'/' && i + 1 < code.size() && code[i + 1] == L'*') {
			i += 2;
			while (i + 1 < code.size() && !(code[i] == L'*' && code[i + 1] == L'/')) {
				++i;
			}
			if (i + 1 >= code.size()) {
				return false;
			}
			i += 2;
			continue;
		}
		break;
	}
	if (i >= code.size()) {
		return false;
	}

	static wchar_t const *const kStatementKeywords[] = {
	    L"if",    L"while",  L"for",      L"do",    L"switch", L"try",
	    L"var",   L"return", L"function", L"with",  L"break",  L"continue",
	    L"throw", L"class",  L"property", L"delete"};
	for (auto const *keyword : kStatementKeywords) {
		size_t const length = wcslen(keyword);
		if (code.compare(i, length, keyword) != 0) {
			continue;
		}
		// Reject a longer identifier that merely starts with the keyword.
		size_t const next = i + length;
		if (next >= code.size() || (!iswalnum(code[next]) && code[next] != L'_')) {
			return true;
		}
	}
	return false;
}

// Resolves Auto and reports whether the snippet must go through the script
// entry point. Explicit modes are honoured as given.
static bool ResolveUseScriptApi(std::wstring const &code, TJSExecMode mode) {
	if (mode == TJSExecMode::Script)
		return true;
	if (mode == TJSExecMode::Expression)
		return false;
	return HasTopLevelSeparator(code) || StartsWithStatementKeyword(code);
}

// Wraps a snippet so a thrown error comes back as a readable string instead of
// only a false return. Real TJS exceptions are objects carrying `.message`; a
// `throw` of a primitive lands in `catch` as a string, so `typeof e ==
// 'Object'` selects the readable form for each case.
static std::wstring WrapTJSProbe(std::wstring const &code, bool useScriptApi) {
	if (useScriptApi) {
		// TVPExecuteScript parses statements natively, so no IIFE is needed: a
		// top-level `try`/`catch` is legal here and a top-level `return` inside
		// the caller's code still sets the result. The trailing ';' guards
		// against a missing final separator (TJS has no automatic semicolon
		// insertion).
		return L"try { " + code +
		       L"\n; } catch(e) { return '!!!TJS_EXCEPTION!!! ' + "
		       L"(typeof e == 'Object' ? e.message : e); }";
	}
	// TVPExecuteExpression needs a single expression; the IIFE is what makes a
	// try/catch expressible here.
	return L"(function(){ try { return (" + code +
	       L"); } catch(e) { return '!!!TJS_EXCEPTION!!! ' + "
	       L"(typeof e == 'Object' ? e.message : e); } })()";
}

bool ExecuteTJSSync(wchar_t const *code,
                    std::string *result,
                    DWORD timeoutMs,
                    TJSExecMode mode,
                    std::string *typeName,
                    bool wrap,
                    std::string *error) {
	if (!g_AcceptTJSCalls.load(std::memory_order_acquire) || !code)
		return false;

	// Reported when this returns, by whichever path: the action-timing line
	// wants the crossings an action made, and only the thread handling one is
	// counted.
	ActionTimingCrossing const crossing;

	bool const useScriptApi = ResolveUseScriptApi(code, mode);
	std::wstring wrappedCode =
	    wrap ? WrapTJSProbe(code, useScriptApi) : std::wstring(code);

	if (IsMainThread()) {
		// Counted, not logged per call. This path runs for every probe -- about
		// sixty a second under load -- and a line each drowned the log so
		// thoroughly that the periodic summaries could not be found in it, on
		// top of the disk traffic it caused.
		unsigned long long const inline_count =
		    g_TJSInlineMainThreadCount.fetch_add(1, std::memory_order_relaxed) + 1;
		if (inline_count == 1 || inline_count % 500 == 0) {
			char message[96];
			sprintf_s(message, "[ExecuteTJSSync] Ran inline on main thread x%llu\n",
			          inline_count);
			Log(message);
		}
		if (g_TJSReady.load()) {
			try {
				tTJSVariant value;
				std::string failure;
				if (!RunGuarded(wrappedCode, &value, useScriptApi, failure)) {
					Log(("[ExecuteTJSSync] TJS error: " + failure + "\n").c_str());
					if (error) {
						*error = failure;
					}
					return false;
				}
				if (result) {
					VariantToUtf8(value, *result);
				}
				if (typeName) {
					*typeName = VariantTypeName(value);
				}
				return true;
			} catch (...) {
				Log("[ExecuteTJSSync] TJS execution threw an exception\n");
				if (error) {
					*error = "TJS execution threw an exception";
				}
				return false;
			}
		}
		Log("[ExecuteTJSSync] TJS not ready on main thread\n");
		return false;
	}

	// Pending state is map-owned. Messages carry IDs, so timeout and teardown
	// cannot leave a dangling pointer in the window queue.
	auto data = std::make_shared<TJSSyncCallData>();
	data->code = wrappedCode;
	data->useScriptApi = useScriptApi;

	if (!data->completedEvent) {
		return false;
	}

	UINT_PTR callId;
	{
		std::lock_guard<std::mutex> lock(g_TJSSyncCallsMutex);
		if (!g_AcceptTJSCalls.load(std::memory_order_acquire)) {
			return false;
		}
		do {
			callId = g_NextTJSSyncCallId.fetch_add(1, std::memory_order_relaxed);
		} while (callId == 0 ||
		         g_TJSSyncCalls.find(callId) != g_TJSSyncCalls.end());
		g_TJSSyncCalls.emplace(callId, data);
		g_TJSSyncCallOrder.push_back(callId);
	}

	// Waited in slices rather than in one block so shutdown is noticed while the
	// game thread is already gone. Waiting the full timeout there added seconds
	// to closing the game and made the window appear to hang.
	DWORD waitResult = WAIT_TIMEOUT;
	for (DWORD waited = 0; waited < timeoutMs; waited += kShutdownCheckMs) {
		DWORD const slice = timeoutMs - waited < kShutdownCheckMs
		                        ? timeoutMs - waited
		                        : kShutdownCheckMs;
		waitResult = WaitForSingleObject(data->completedEvent, slice);
		if (waitResult == WAIT_OBJECT_0) {
			break;
		}
		if (g_TJSShuttingDown.load(std::memory_order_acquire)) {
			break;
		}
	}
	bool completed = waitResult == WAIT_OBJECT_0;
	bool executed = completed && data->executed;
	if (executed && result) {
		*result = data->resultUtf8;
	}
	if (executed && typeName) {
		*typeName = data->resultType;
	}
	if (!completed) {
		data->cancelled.store(true, std::memory_order_release);
		Log("  [ExecuteTJSSync] Timed out waiting for the game thread\n");
	} else if (!executed && error) {
		// Written by the game thread before it signalled, so reading it here is
		// safe: that thread is done with it.
		*error = data->resultError;
	}
	if (completed && !executed) {
		// The game thread answered but skipped the call: cancelled, or TJS not
		// ready. Logged, because the caller only sees false either way.
		Log("  [ExecuteTJSSync] Game thread skipped the call (not executed)\n");
	}
	// Remove from map now that wait is complete: keeps the shared_ptr alive until
	// after WaitForSingleObject finishes, preventing use-after-free on the event.
	TakeTJSSyncCall(callId);
	return executed;
}

void TryInitTJS() {
	if (g_TJSReady.load())
		return;

	__try {
		iTJSDispatch2 *dispatch = TVPGetScriptDispatch();
		if (dispatch) {
			g_ScriptDispatch = dispatch;
			g_TJSReady.store(true);
			Log("TJS initialized successfully!\n");
			OutputDebugStringW(L"[NEURO PLUGIN] TJS initialized!\n");
		}
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		Log("TryInitTJS: EXCEPTION caught!\n");
	}
}

bool IsTJSReady() {
	if (g_TJSReady.load())
		return true;
	TryInitTJS();
	return g_TJSReady.load();
}
