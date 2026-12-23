#pragma once

#include <atomic>
#include <string>

// Action handlers run synchronously on the Neuro polling thread. The string
// references remain valid only for the duration of the callback.
using NeuroActionHandler = void (*)(std::string const &id,
                                    std::string const &name,
                                    std::string const &data);

void NeuroSetActionHandler(NeuroActionHandler handler);

// Called on the polling thread each time a session is established, including
// reconnects after a drop.
using NeuroSessionHandler = void (*)();
void NeuroSetSessionHandler(NeuroSessionHandler handler);

bool NeuroConnect(char const *url, char const *gameName);
void NeuroAutoConnect();
// Non-blocking disconnect request, safe to call from the game's main thread.
void NeuroRequestDisconnect();
void NeuroDisconnect();

bool NeuroIsConnected();
std::string NeuroCharacterId();
bool NeuroIsReady();

bool NeuroSendContext(char const *message, bool silent);
bool NeuroSendSpeechStarted(char const *speaker,
                            char const *text,
                            int durationMs,
                            bool expectReply);
void NeuroSendSpeechEnded(bool textAppearing);
void NeuroReleaseSpeechEnd();

struct NeuroRegisteredAction {
	char const *name;
	char const *description;
	char const *jsonSchema;
};
bool NeuroSetRegisteredActions(NeuroRegisteredAction const *actions,
                               int actionCount);
bool NeuroRegisterAction(char const *name,
                         char const *description,
                         char const *jsonSchema);
bool NeuroUnregisterAction(char const *name);
bool NeuroReregisterActions();
bool NeuroActionIsRegistered(char const *name);
bool NeuroSendActionResult(char const *id, bool success, char const *message);
extern std::atomic<bool> g_LastActionResultSucceeded;
bool NeuroForceAction(char const *state,
                      char const *query,
                      char const **actionNames,
                      int actionCount,
                      bool ephemeral);
