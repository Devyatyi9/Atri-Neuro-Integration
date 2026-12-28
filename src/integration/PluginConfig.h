#pragma once

#include <string>

#include "AutoPause.h"
#include "SongLyrics.h"

// One-time in-game settings applied by the plugin on a first run.
enum class FirstRunMode {
	Auto,
	Apply,
	Skip,
};

enum class ObserverMode {
	// Full control over the game.
	Off,
	// Advance dialogue and pick story choices, plus read-only queries and the
	// notebook; menus, saves, and settings stay with the player.
	Dialogue,
	// Read-only queries and the notebook only; no game UI control.
	Watch,
};

enum class SpeechMessagesMode {
	// Send voiced lines as speech/started and speech/ended.
	On,
	// Send voiced lines as silent context (silent: true).
	Silent,
	// Send voiced lines as regular context (silent: false).
	Context,
};

enum class QuickMenuMode {
	// Buttons stay behind open_quick_menu / close_quick_menu.
	Panel,
	// Quick-menu actions stay registered directly in play without opening the
	// bar.
	Direct,
};

struct PluginConfig {
	// WebSocket endpoint for Neuro; empty falls back to NEURO_WS_URL.
	std::string WsUrl;
	FirstRunMode FirstRun;
	// Comma-separated action names never registered with Neuro.
	std::string DisabledActions;
	ObserverMode Observer;
	QuickMenuMode QuickMenu;
	bool LinkIndicator;
	bool Notebook;
	// Restrict Neuro's notebook to story sections where Atri has hers.
	bool NotebookStoryGate;
	bool TitleOverlay;
	bool AllowSaveOverwrite;
	bool AllowSaveDelete;
	// Send voiced lines as speech, silent context, or regular context.
	SpeechMessagesMode SpeechMessages;
	bool VoiceDescriptions;
	AutoPauseRules AutoPause;
	bool AudioContext;
	bool AudioContextMusic;
	bool AudioContextSounds;
	SongLyricsSettings SongLyrics;
};

PluginConfig const &GetPluginConfig();

// Runtime-switchable options; changes are not written back to disk.
bool ApplyRuntimeOption(PluginConfig &config,
                        std::string const &key,
                        std::string const &value);
std::string RuntimeOptionValue(PluginConfig const &config,
                               std::string const &key);
bool SetPluginOption(std::string const &key, std::string const &value);
std::string GetPluginOption(std::string const &key);

PluginConfig ParsePluginConfig(std::wstring const &text);
void ApplyCommandLine(PluginConfig &config, std::wstring const &commandLine);
std::wstring CommandLineConfigPath(std::wstring const &commandLine);

std::wstring const &GetPluginConfigSource();
bool PluginConfigWasCreated();

// Adds ws:// when an address omits a scheme; leaves existing schemes intact.
std::string EnsureWsScheme(std::string const &address);

// Whole-name match against Observer and DisabledActions.
bool PluginConfigActionDisabled(PluginConfig const &config, char const *name);
bool PluginConfigActionDisabled(char const *name);

std::string GetInstanceBanner();
