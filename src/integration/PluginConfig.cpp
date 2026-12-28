#include "PluginConfig.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

std::wstring g_ConfigSource;
bool g_ConfigCreated = false;

wchar_t const *const kDefaultConfigText =
    L"; Neuro integration plugin settings.\n"
    L"; Written on first launch when no config exists; existing files are "
    L"never overwritten.\n"
    L"; Any key can also be overridden on the command line as "
    L"-neuro-<key>=<value>.\n"
    L"\n"
    L"; Where Neuro is. Used ahead of the NEURO_WS_URL environment variable.\n"
    L";   ws_url = ws://localhost:8000     (ws:// may be left out)\n"
    L"ws_url =\n"
    L"\n"
    L"; The one-time settings the plugin applies on a first run:\n"
    L";   auto  -- once, on a profile that has not had them (the default)\n"
    L";   apply -- on every start, whatever the profile says\n"
    L";   skip  -- never; leave the player's own game settings untouched\n"
    L"first_run = auto\n"
    L"\n"
    L"; Actions Neuro is never offered, by name, separated by commas.\n"
    L";   disabled_actions = skip_movie, select_choice\n"
    L"disabled_actions =\n"
    L"\n"
    L"; Co-play observer mode:\n"
    L";   off      -- full control over the game (the default)\n"
    L";   dialogue -- advance_text and select_choice, plus read-only queries "
    L"and the notebook\n"
    L";   on/watch -- read-only queries and the notebook only\n"
    L"observer = off\n"
    L"\n"
    L"; Let Neuro save over an occupied slot. The game's own confirmation "
    L"still applies.\n"
    L"allow_save_overwrite = off\n"
    L"\n"
    L"; Let Neuro erase saves and kept voice lines.\n"
    L"allow_save_delete = off\n"
    L"\n"
    L"; Pause auto mode so Neuro has a quiet moment to speak: off, line, or "
    L"boundary.\n"
    L"auto_pause = boundary\n"
    L"auto_pause_min_lines = 4\n"
    L"auto_pause_max_lines = 12\n"
    L"auto_pause_wait = 8\n"
    L"auto_pause_max_wait = 60\n"
    L"\n"
    L"; The red dot that blinks in a corner of the game while the link to "
    L"Neuro is down.\n"
    L"link_indicator = on\n"
    L"\n"
    L"; Neuro's notebook: pages she can write and read back during the game.\n"
    L"notebook = on\n"
    L"\n"
    L"; She has a notebook only while Atri does in the story. Off: one "
    L"notebook through the whole game.\n"
    L"notebook_story_gate = on\n"
    L"\n"
    L"; Send voiced lines as speech so Neuro does not talk over them. Off "
    L"sends them as plain context.\n"
    L"speech_messages = on\n"
    L"\n"
    L"; Say how a voice sounds beside the speaker's name the first time it is "
    L"heard.\n"
    L"voice_descriptions = on\n"
    L"\n"
    L"; Tell Neuro what she would hear: music and sound effects.\n"
    L"audio_context = on\n"
    L"audio_context_music = on\n"
    L"audio_context_sounds = on\n"
    L"\n"
    L"; Timed song lyrics for opening and ending songs.\n"
    L"; language: en, jp, both. grouping: stanzas, lines.\n"
    L"song_lyrics = on\n"
    L"song_lyrics_language = en\n"
    L"song_lyrics_grouping = stanzas\n"
    L"\n"
    L"; Picture over the second title background, once all CGs are "
    L"collected.\n"
    L"title_overlay = on\n";

bool ReadSwitch(std::wstring const &value, bool &out) {
	if (value == L"on" || value == L"true" || value == L"yes" || value == L"1") {
		out = true;
		return true;
	}
	if (value == L"off" || value == L"false" || value == L"no" || value == L"0") {
		out = false;
		return true;
	}
	return false;
}

bool ReadLyricsLanguage(std::wstring const &value, LyricsLanguage &out) {
	if (value == L"en" || value == L"english" || value == L"translation") {
		out = LyricsLanguage::English;
		return true;
	}
	if (value == L"jp" || value == L"japanese" || value == L"original") {
		out = LyricsLanguage::Japanese;
		return true;
	}
	if (value == L"both") {
		out = LyricsLanguage::Both;
		return true;
	}
	return false;
}

bool ReadLyricsGrouping(std::wstring const &value, LyricsGrouping &out) {
	if (value == L"stanzas") {
		out = LyricsGrouping::Stanzas;
		return true;
	}
	if (value == L"lines") {
		out = LyricsGrouping::Lines;
		return true;
	}
	return false;
}

bool ReadAutoPauseMode(std::wstring const &value, AutoPauseMode &out) {
	if (value == L"off") {
		out = AutoPauseMode::Off;
		return true;
	}
	if (value == L"line") {
		out = AutoPauseMode::Line;
		return true;
	}
	if (value == L"boundary") {
		out = AutoPauseMode::Boundary;
		return true;
	}
	return false;
}

bool ReadObserverMode(std::wstring const &value, ObserverMode &out) {
	if (value == L"off" || value == L"false" || value == L"no" || value == L"0") {
		out = ObserverMode::Off;
		return true;
	}
	if (value == L"dialogue" || value == L"story" || value == L"advance") {
		out = ObserverMode::Dialogue;
		return true;
	}
	if (value == L"on" || value == L"watch" || value == L"true" ||
	    value == L"yes" || value == L"1") {
		out = ObserverMode::Watch;
		return true;
	}
	return false;
}

bool ReadSpeechMessagesMode(std::wstring const &value,
                            SpeechMessagesMode &out) {
	if (value == L"on" || value == L"true" || value == L"yes" || value == L"1") {
		out = SpeechMessagesMode::On;
		return true;
	}
	if (value == L"off" || value == L"silent" || value == L"false" ||
	    value == L"no" || value == L"0") {
		out = SpeechMessagesMode::Silent;
		return true;
	}
	if (value == L"context") {
		out = SpeechMessagesMode::Context;
		return true;
	}
	return false;
}

bool ReadQuickMenuMode(std::wstring const &value, QuickMenuMode &out) {
	if (value == L"panel" || value == L"collapsed" || value == L"bar") {
		out = QuickMenuMode::Panel;
		return true;
	}
	if (value == L"direct" || value == L"flat" || value == L"open") {
		out = QuickMenuMode::Direct;
		return true;
	}
	return false;
}

bool ReadPositiveInt(std::wstring const &value, int &out) {
	if (value.empty()) {
		return false;
	}
	for (wchar_t const ch : value) {
		if (ch < L'0' || ch > L'9') {
			return false;
		}
	}
	int const number = _wtoi(value.c_str());
	if (number <= 0) {
		return false;
	}
	out = number;
	return true;
}

std::string Narrow(std::wstring const &text) {
	if (text.empty()) {
		return std::string();
	}
	int const size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
	                                     static_cast<int>(text.size()), nullptr,
	                                     0, nullptr, nullptr);
	if (size <= 0) {
		return std::string();
	}
	std::string narrow(static_cast<std::size_t>(size), '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
	                    &narrow[0], size, nullptr, nullptr);
	return narrow;
}

std::wstring Widen(std::string const &text) {
	if (text.empty()) {
		return std::wstring();
	}
	int const size = MultiByteToWideChar(
	    CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
	if (size <= 0) {
		return std::wstring();
	}
	std::wstring wide(static_cast<std::size_t>(size), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
	                    &wide[0], size);
	return wide;
}

std::wstring Trim(std::wstring const &text) {
	std::size_t const first = text.find_first_not_of(L" \t\r\n");
	if (first == std::wstring::npos) {
		return std::wstring();
	}
	std::size_t const last = text.find_last_not_of(L" \t\r\n");
	return text.substr(first, last - first + 1);
}

std::wstring DirectoryOf(std::wstring const &path) {
	std::size_t const slash = path.find_last_of(L"\\/");
	return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring StemOf(std::wstring const &path) {
	std::size_t const slash = path.find_last_of(L"\\/");
	std::wstring const file =
	    slash == std::wstring::npos ? path : path.substr(slash + 1);
	std::size_t const dot = file.find_last_of(L'.');
	return dot == std::wstring::npos ? file : file.substr(0, dot);
}

bool Exists(std::wstring const &path) {
	return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring FindConfigFile() {
	wchar_t fromEnvironment[MAX_PATH] = {};
	DWORD const length = GetEnvironmentVariableW(L"NEURO_PLUGIN_CONFIG",
	                                             fromEnvironment, MAX_PATH);
	if (length > 0 && length < MAX_PATH) {
		return fromEnvironment;
	}

	wchar_t exePath[MAX_PATH] = {};
	if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) {
		return std::wstring();
	}
	std::wstring const directory = DirectoryOf(exePath);
	std::wstring const prefix =
	    directory.empty() ? std::wstring() : directory + L"\\";

	wchar_t const *const kNames[] = {L".neuro.ini", L".neuro.cfg"};
	for (auto const *suffix : kNames) {
		std::wstring const named = prefix + StemOf(exePath) + suffix;
		if (Exists(named)) {
			return named;
		}
	}
	wchar_t const *const kShared[] = {L"neuro.ini", L"neuro_plugin.cfg"};
	for (auto const *name : kShared) {
		std::wstring const shared = prefix + name;
		if (Exists(shared)) {
			return shared;
		}
	}
	return std::wstring();
}

std::wstring DefaultConfigPath() {
	wchar_t exePath[MAX_PATH] = {};
	if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) {
		return std::wstring();
	}
	std::wstring const directory = DirectoryOf(exePath);
	return (directory.empty() ? std::wstring() : directory + L"\\") +
	       L"neuro.ini";
}

bool WriteDefaultConfig(std::wstring const &path) {
	if (path.empty() || Exists(path)) {
		return false;
	}
	FILE *file = nullptr;
	if (_wfopen_s(&file, path.c_str(), L"wt, ccs=UTF-8") != 0 || !file) {
		return false;
	}
	bool const written = fputws(kDefaultConfigText, file) >= 0;
	fclose(file);
	return written;
}

void ApplySetting(PluginConfig &config,
                  std::wstring const &key,
                  std::wstring const &value) {
	if (key == L"link_indicator") {
		ReadSwitch(value, config.LinkIndicator);
		return;
	}
	if (key == L"notebook") {
		ReadSwitch(value, config.Notebook);
		return;
	}
	if (key == L"notebook_story_gate") {
		ReadSwitch(value, config.NotebookStoryGate);
		return;
	}
	if (key == L"title_overlay") {
		ReadSwitch(value, config.TitleOverlay);
		return;
	}
	if (key == L"allow_save_overwrite") {
		ReadSwitch(value, config.AllowSaveOverwrite);
		return;
	}
	if (key == L"allow_save_delete") {
		ReadSwitch(value, config.AllowSaveDelete);
		return;
	}
	if (key == L"speech_messages") {
		ReadSpeechMessagesMode(value, config.SpeechMessages);
		return;
	}
	if (key == L"quick_menu") {
		ReadQuickMenuMode(value, config.QuickMenu);
		return;
	}
	if (key == L"voice_descriptions") {
		ReadSwitch(value, config.VoiceDescriptions);
		return;
	}
	if (key == L"auto_pause") {
		ReadAutoPauseMode(value, config.AutoPause.mode);
		return;
	}
	if (key == L"auto_pause_min_lines" || key == L"auto_pause_max_lines" ||
	    key == L"auto_pause_wait" || key == L"auto_pause_max_wait") {
		int number = 0;
		if (!ReadPositiveInt(value, number)) {
			return;
		}
		if (key == L"auto_pause_min_lines") {
			config.AutoPause.minLines = number;
		} else if (key == L"auto_pause_max_lines") {
			config.AutoPause.maxLines = number;
		} else if (key == L"auto_pause_wait") {
			config.AutoPause.waitMs = number * 1000ull;
		} else {
			config.AutoPause.maxWaitMs = number * 1000ull;
		}
		return;
	}
	if (key == L"audio_context") {
		ReadSwitch(value, config.AudioContext);
		return;
	}
	if (key == L"audio_context_music") {
		ReadSwitch(value, config.AudioContextMusic);
		return;
	}
	if (key == L"audio_context_sounds") {
		ReadSwitch(value, config.AudioContextSounds);
		return;
	}
	if (key == L"song_lyrics") {
		ReadSwitch(value, config.SongLyrics.enabled);
		return;
	}
	if (key == L"song_lyrics_language") {
		ReadLyricsLanguage(value, config.SongLyrics.language);
		return;
	}
	if (key == L"song_lyrics_grouping") {
		ReadLyricsGrouping(value, config.SongLyrics.grouping);
		return;
	}
	if (key == L"ws_url") {
		config.WsUrl = EnsureWsScheme(Narrow(value));
		return;
	}
	if (key == L"disabled_actions") {
		config.DisabledActions = Narrow(value);
		return;
	}
	if (key == L"observer") {
		ReadObserverMode(value, config.Observer);
		return;
	}
	if (key == L"first_run") {
		if (value == L"auto") {
			config.FirstRun = FirstRunMode::Auto;
		} else if (value == L"apply") {
			config.FirstRun = FirstRunMode::Apply;
		} else if (value == L"skip") {
			config.FirstRun = FirstRunMode::Skip;
		}
		return;
	}
	// Unknown keys are ignored for forward and dev-config compatibility.
}

std::vector<std::wstring> SplitCommandLine(std::wstring const &commandLine) {
	std::vector<std::wstring> arguments;
	std::wstring current;
	bool quoted = false;
	bool started = false;
	for (wchar_t const character : commandLine) {
		if (character == L'"') {
			quoted = !quoted;
			started = true;
			continue;
		}
		if (!quoted && (character == L' ' || character == L'\t')) {
			if (started) {
				arguments.push_back(current);
				current.clear();
				started = false;
			}
			continue;
		}
		current += character;
		started = true;
	}
	if (started) {
		arguments.push_back(current);
	}
	return arguments;
}

bool ReadArgument(std::wstring const &argument,
                  std::wstring &key,
                  std::wstring &value) {
	std::wstring rest = argument;
	if (rest.compare(0, 2, L"--") == 0) {
		rest.erase(0, 2);
	} else if (!rest.empty() && (rest[0] == L'-' || rest[0] == L'/')) {
		rest.erase(0, 1);
	} else {
		return false;
	}
	if (rest.compare(0, 6, L"neuro-") != 0) {
		return false;
	}
	rest.erase(0, 6);
	std::size_t const equals = rest.find(L'=');
	if (equals == std::wstring::npos) {
		return false;
	}
	key = Trim(rest.substr(0, equals));
	value = Trim(rest.substr(equals + 1));
	for (wchar_t &character : key) {
		if (character == L'-') {
			character = L'_';
		}
	}
	return !key.empty();
}

std::wstring ReadWholeFile(std::wstring const &path) {
	FILE *file = nullptr;
	if (_wfopen_s(&file, path.c_str(), L"rt, ccs=UTF-8") != 0 || !file) {
		return std::wstring();
	}
	std::wstring text;
	wchar_t line[512] = {};
	while (fgetws(line, _countof(line), file)) {
		text += line;
	}
	fclose(file);
	return text.empty() ? std::wstring(L"\n") : text;
}

PluginConfig LoadConfig() {
	std::wstring const commandLine = GetCommandLineW();
	std::wstring path = CommandLineConfigPath(commandLine);
	if (path.empty()) {
		path = FindConfigFile();
	}
	if (path.empty()) {
		path = DefaultConfigPath();
	}
	if (!path.empty() && WriteDefaultConfig(path)) {
		g_ConfigCreated = true;
	}
	PluginConfig config = ParsePluginConfig(std::wstring());
	if (!path.empty()) {
		std::wstring const text = ReadWholeFile(path);
		if (!text.empty()) {
			g_ConfigSource = path;
			config = ParsePluginConfig(text);
		}
	}
	ApplyCommandLine(config, commandLine);
	return config;
}

std::mutex g_RuntimeStringMutex;

PluginConfig &MutableConfig() {
	static PluginConfig config = LoadConfig();
	return config;
}

struct RuntimeSwitch {
	char const *key;
	bool PluginConfig::*field;
};

constexpr RuntimeSwitch kRuntimeSwitches[] = {
    {"allow_save_overwrite", &PluginConfig::AllowSaveOverwrite},
    {"allow_save_delete", &PluginConfig::AllowSaveDelete},
    {"audio_context_music", &PluginConfig::AudioContextMusic},
    {"audio_context_sounds", &PluginConfig::AudioContextSounds},
    {"notebook", &PluginConfig::Notebook},
    {"notebook_story_gate", &PluginConfig::NotebookStoryGate},
    {"title_overlay", &PluginConfig::TitleOverlay},
    {"link_indicator", &PluginConfig::LinkIndicator},
};

RuntimeSwitch const *FindSwitch(std::string const &key) {
	for (RuntimeSwitch const &entry : kRuntimeSwitches) {
		if (key == entry.key) {
			return &entry;
		}
	}
	return nullptr;
}

bool IsObserverAllowedAction(ObserverMode mode, char const *name) {
	if (mode == ObserverMode::Off) {
		return true;
	}
	if (mode == ObserverMode::Dialogue &&
	    (std::strcmp(name, "advance_text") == 0 ||
	     std::strcmp(name, "select_choice") == 0)) {
		return true;
	}
	static char const *const kAllowed[] = {
	    "read_current_line", "read_recent_lines", "check_music",
	    "read_backlog",      "read_save_slot",    "read_shortcuts",
	    "open_notebook",     "read_page",         "write_note",
	    "annotate_line",     "strike_text",       "close_notebook",
	};
	for (char const *entry : kAllowed) {
		if (std::strcmp(name, entry) == 0) {
			return true;
		}
	}
	return false;
}

bool ActionInList(std::string const &list, char const *name) {
	std::string const wanted(name);
	std::size_t start = 0;
	while (start <= list.size()) {
		std::size_t const comma = list.find(',', start);
		std::size_t const end = comma == std::string::npos ? list.size() : comma;
		std::size_t const first = list.find_first_not_of(" \t", start);
		if (first != std::string::npos && first < end) {
			std::size_t const last = list.find_last_not_of(" \t", end - 1);
			if (list.compare(first, last - first + 1, wanted) == 0) {
				return true;
			}
		}
		if (comma == std::string::npos) {
			break;
		}
		start = comma + 1;
	}
	return false;
}

}  // namespace

PluginConfig ParsePluginConfig(std::wstring const &text) {
	PluginConfig config;
	config.FirstRun = FirstRunMode::Auto;
	config.Observer = ObserverMode::Off;
	config.QuickMenu = QuickMenuMode::Panel;
	config.LinkIndicator = true;
	config.Notebook = true;
	config.NotebookStoryGate = true;
	config.TitleOverlay = true;
	config.AllowSaveOverwrite = false;
	config.AllowSaveDelete = false;
	config.SpeechMessages = SpeechMessagesMode::On;
	config.VoiceDescriptions = true;
	config.AutoPause = {AutoPauseMode::Boundary, 4, 12, 8000, 60000};
	config.AudioContext = true;
	config.AudioContextMusic = true;
	config.AudioContextSounds = true;
	config.SongLyrics = {true, LyricsLanguage::English, LyricsGrouping::Stanzas};

	std::size_t start = 0;
	while (start <= text.size()) {
		std::size_t const end = text.find(L'\n', start);
		std::wstring const line = Trim(text.substr(
		    start, end == std::wstring::npos ? std::wstring::npos : end - start));
		if (!line.empty() && line[0] != L'#' && line[0] != L';') {
			std::size_t const equals = line.find(L'=');
			if (equals != std::wstring::npos) {
				ApplySetting(config, Trim(line.substr(0, equals)),
				             Trim(line.substr(equals + 1)));
			}
		}
		if (end == std::wstring::npos) {
			break;
		}
		start = end + 1;
	}
	return config;
}

void ApplyCommandLine(PluginConfig &config, std::wstring const &commandLine) {
	for (std::wstring const &argument : SplitCommandLine(commandLine)) {
		std::wstring key;
		std::wstring value;
		if (!ReadArgument(argument, key, value) || key == L"config") {
			continue;
		}
		ApplySetting(config, key, value);
	}
}

std::wstring CommandLineConfigPath(std::wstring const &commandLine) {
	std::wstring path;
	for (std::wstring const &argument : SplitCommandLine(commandLine)) {
		std::wstring key;
		std::wstring value;
		if (ReadArgument(argument, key, value) && key == L"config") {
			path = value;
		}
	}
	return path;
}

PluginConfig const &GetPluginConfig() {
	return MutableConfig();
}

bool ApplyRuntimeOption(PluginConfig &config,
                        std::string const &key,
                        std::string const &value) {
	std::wstring const word = Trim(Widen(value));
	if (key == "song_lyrics") {
		return ReadSwitch(word, config.SongLyrics.enabled);
	}
	if (key == "song_lyrics_language") {
		return ReadLyricsLanguage(word, config.SongLyrics.language);
	}
	if (key == "song_lyrics_grouping") {
		return ReadLyricsGrouping(word, config.SongLyrics.grouping);
	}
	if (key == "auto_pause") {
		return ReadAutoPauseMode(word, config.AutoPause.mode);
	}
	if (key == "auto_pause_min_lines" || key == "auto_pause_max_lines" ||
	    key == "auto_pause_wait" || key == "auto_pause_max_wait") {
		int number = 0;
		if (!ReadPositiveInt(word, number)) {
			return false;
		}
		if (key == "auto_pause_min_lines") {
			config.AutoPause.minLines = number;
		} else if (key == "auto_pause_max_lines") {
			config.AutoPause.maxLines = number;
		} else if (key == "auto_pause_wait") {
			config.AutoPause.waitMs = number * 1000ull;
		} else {
			config.AutoPause.maxWaitMs = number * 1000ull;
		}
		return true;
	}
	if (key == "disabled_actions") {
		config.DisabledActions = Narrow(word);
		return true;
	}
	if (key == "observer") {
		return ReadObserverMode(word, config.Observer);
	}
	if (key == "speech_messages") {
		return ReadSpeechMessagesMode(word, config.SpeechMessages);
	}
	if (key == "quick_menu") {
		return ReadQuickMenuMode(word, config.QuickMenu);
	}
	RuntimeSwitch const *const entry = FindSwitch(key);
	if (entry == nullptr) {
		return false;
	}
	return ReadSwitch(word, config.*(entry->field));
}

std::string RuntimeOptionValue(PluginConfig const &config,
                               std::string const &key) {
	if (key == "song_lyrics") {
		return config.SongLyrics.enabled ? "on" : "off";
	}
	if (key == "song_lyrics_language") {
		switch (config.SongLyrics.language) {
			case LyricsLanguage::English:
				return "en";
			case LyricsLanguage::Japanese:
				return "jp";
			case LyricsLanguage::Both:
				return "both";
		}
	}
	if (key == "song_lyrics_grouping") {
		return config.SongLyrics.grouping == LyricsGrouping::Stanzas ? "stanzas"
		                                                             : "lines";
	}
	if (key == "auto_pause") {
		switch (config.AutoPause.mode) {
			case AutoPauseMode::Off:
				return "off";
			case AutoPauseMode::Line:
				return "line";
			case AutoPauseMode::Boundary:
				return "boundary";
		}
	}
	if (key == "auto_pause_min_lines") {
		return std::to_string(config.AutoPause.minLines);
	}
	if (key == "auto_pause_max_lines") {
		return std::to_string(config.AutoPause.maxLines);
	}
	if (key == "auto_pause_wait") {
		return std::to_string(config.AutoPause.waitMs / 1000ull);
	}
	if (key == "auto_pause_max_wait") {
		return std::to_string(config.AutoPause.maxWaitMs / 1000ull);
	}
	if (key == "disabled_actions") {
		return config.DisabledActions;
	}
	if (key == "observer") {
		switch (config.Observer) {
			case ObserverMode::Off:
				return "off";
			case ObserverMode::Dialogue:
				return "dialogue";
			case ObserverMode::Watch:
				return "on";
		}
	}
	if (key == "speech_messages") {
		switch (config.SpeechMessages) {
			case SpeechMessagesMode::On:
				return "on";
			case SpeechMessagesMode::Silent:
				return "silent";
			case SpeechMessagesMode::Context:
				return "context";
		}
	}
	if (key == "quick_menu") {
		return config.QuickMenu == QuickMenuMode::Direct ? "direct" : "panel";
	}
	RuntimeSwitch const *const entry = FindSwitch(key);
	if (entry == nullptr) {
		return {};
	}
	return config.*(entry->field) ? "on" : "off";
}

bool SetPluginOption(std::string const &key, std::string const &value) {
	std::lock_guard<std::mutex> lock(g_RuntimeStringMutex);
	return ApplyRuntimeOption(MutableConfig(), key, value);
}

std::string GetPluginOption(std::string const &key) {
	std::lock_guard<std::mutex> lock(g_RuntimeStringMutex);
	return RuntimeOptionValue(MutableConfig(), key);
}

std::wstring const &GetPluginConfigSource() {
	GetPluginConfig();
	return g_ConfigSource;
}

bool PluginConfigWasCreated() {
	GetPluginConfig();
	return g_ConfigCreated;
}

std::string EnsureWsScheme(std::string const &address) {
	if (address.empty() || address.find("://") != std::string::npos) {
		return address;
	}
	return "ws://" + address;
}

bool PluginConfigActionDisabled(PluginConfig const &config, char const *name) {
	if (name == nullptr || *name == 0) {
		return false;
	}
	if (!IsObserverAllowedAction(config.Observer, name)) {
		return true;
	}
	return ActionInList(config.DisabledActions, name);
}

bool PluginConfigActionDisabled(char const *name) {
	if (name == nullptr || *name == 0) {
		return false;
	}
	ObserverMode observer = ObserverMode::Off;
	std::string list;
	{
		std::lock_guard<std::mutex> lock(g_RuntimeStringMutex);
		PluginConfig const &config = GetPluginConfig();
		observer = config.Observer;
		list = config.DisabledActions;
	}
	if (!IsObserverAllowedAction(observer, name)) {
		return true;
	}
	return ActionInList(list, name);
}

std::string GetInstanceBanner() {
	wchar_t exePath[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exePath, MAX_PATH);

	std::wstring wide = L"# instance pid=";
	wide += std::to_wstring(GetCurrentProcessId());
	wide += L" exe=";
	wide += exePath;
	wide += L" config=";
	wide += GetPluginConfigSource().empty() ? L"(defaults)"
	                                        : GetPluginConfigSource().c_str();
	wide += L"\n";
	return Narrow(wide);
}
