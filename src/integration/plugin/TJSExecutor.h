#pragma once

#include <windows.h>

#include <string>

bool InitializeTJSExecutor();
bool InitializeTJSContinuousEventHook();
// Runs `callback` on the game's main thread from the continuous hook before
// normal upkeep starts, until it returns true.
void SetMainThreadInitCallback(bool (*callback)());
void BeginTJSExecutorShutdown();
void ShutdownTJSExecutor();
void StopAcceptingTJSCalls();
void TryInitTJS();
bool IsTJSReady();
bool IsMainThread();

// Expression uses TVPExecuteExpression; Script uses TVPExecuteScript; Auto
// picks by scanning for a top-level statement separator.
enum class TJSExecMode { Auto, Expression, Script };

void ExecuteTJSAsync(wchar_t const *code, TJSExecMode mode = TJSExecMode::Auto);

void SetEngineCatchEnabled(bool on);
bool EngineCatchEnabled();
unsigned long long TJSBreathingCallbackCount();

// Runs code on the game's main thread and returns the UTF-8 result.
bool ExecuteTJSSync(wchar_t const *code,
                    std::string *result,
                    DWORD timeoutMs = 5000,
                    TJSExecMode mode = TJSExecMode::Auto,
                    std::string *typeName = nullptr,
                    bool wrap = true,
                    std::string *error = nullptr);
