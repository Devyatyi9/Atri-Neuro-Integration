#pragma once

#include <string>

#include "AutoPause.h"
#include "SongLyrics.h"

// The plugin's settings, as a file beside the game's exe.
//
// Some of them are the ones two copies of the game cannot share: the TCP port
// is one number for the whole machine, and the logs are opened by a fixed name
// in the game's own directory. Run a second copy with both left at their
// defaults and neither instance is usable -- the logs are written by two
// processes at once, and the listening socket is opened with SO_REUSEADDR,
// which on Windows lets the second bind succeed and then hands connections to
// whichever socket the stack picks. The rest are choices a player makes: where
// Neuro is, what the plugin may do, what it writes down.
//
// Read once, on first use, and never reread: the port cannot change under a
// listening socket, and a log path cannot change under an open file.
// What to do about the one-time settings the plugin applies on a first run.
enum class FirstRunMode {
	// Apply them once, on a profile that has not seen them. What the plugin has
	// always done, and what the flag in the game's own system variables decides.
	Auto,
	// Apply them on every start, whatever the flag says. For getting them back
	// after the game's settings screen changed them.
	Apply,
	// Never apply them. For a player who wants their own settings left alone.
	Skip,
};

enum class ObserverMode {
	// Full control over the game.
	Off,
	// Co-play: advance dialogue and pick story choices, plus read-only queries
	// and the notebook; menus, saves, and settings stay with the player.
	Dialogue,
	// Watch only: read-only queries and the notebook, no game UI control.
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
	int TcpPort;
	// Where the logs are written. Empty means the process's current directory,
	// which is what every earlier version did.
	std::wstring LogDirectory;
	// Stamp every line of the tag log with the wall clock. Off by default: the
	// log is read far more often than it is joined against anything, and the
	// stamps double the width of a line that is otherwise a field and a value.
	// Turn it on to line the log up against another process's record of the
	// same run -- what the game reported and what went over the wire are two
	// separate stories, and only a shared clock tells which came first.
	bool LogTimestamps;
	// One line per action saying where its time went. Off by default: a route
	// sends thousands of actions, and this is only wanted while the latency is
	// being measured.
	bool LogActionTiming;
	// Whether the plugin writes its logs at all. The release build will decide
	// this at compile time; here it is a switch, because a run that is being
	// measured wants the logs and a run that is being played does not.
	bool Logs;
	// Where Neuro is. Empty means "not configured here", and the environment
	// variable decides instead -- a file that names an address is more
	// deliberate than a variable left over in a shell, so the file wins.
	std::string WsUrl;
	FirstRunMode FirstRun;
	// Actions never registered with Neuro, by name. Ordinary text as written in
	// the file, separated by commas.
	std::string DisabledActions;
	// Co-play observer mode: off, dialogue (advance_text + select_choice), or
	// watch/on (read-only queries and the notebook only).
	ObserverMode Observer;
	QuickMenuMode QuickMenu;
	// The red dot that blinks in the corner while the link is down.
	bool LinkIndicator;
	// Neuro's notebook: pages she can write and read back.
	bool Notebook;
	// Whether she has a notebook only while Atri does. Off, there is one
	// notebook through the whole game.
	bool NotebookStoryGate;
	// Neuro's or Evil's picture over the second title background.
	bool TitleOverlay;
	// Whether the plugin watches the game's Direct3D calls and logs them.
	bool D3DWatch;
	// Whether Neuro is told, once per place, that a game script raised an
	// exception.
	bool ErrorNotices;
	// Whether save_game may write over an occupied slot.
	bool AllowSaveOverwrite;
	// Whether a save or a kept voice line may be erased.
	bool AllowSaveDelete;
	// How voiced lines are sent: as speech, silent context, or regular context.
	SpeechMessagesMode SpeechMessages;
	// Whether a speaker's name carries how the voice sounds, the first time it
	// is heard, worded by the table in neuro-assets.
	bool VoiceDescriptions;
	// Where auto mode waits for Neuro to speak, and for how long.
	AutoPauseRules AutoPause;
	// Whether Neuro is told what she would hear: music, looping background
	// sounds and sound effects, worded by the table in neuro-assets.
	bool AudioContext;
	// The two kinds apart, under the switch above: the music, and the sounds
	// -- looping background sounds and sound effects.
	bool AudioContextMusic;
	bool AudioContextSounds;
	// Timed lyrics for opening and ending songs, from neuro-assets\tsv\op.tsv
	// and ed.tsv.
	SongLyricsSettings SongLyrics;
};

PluginConfig const &GetPluginConfig();

// The settings that can be changed while the game runs: switches read at the
// moment of use. `value` takes the file's words. False for any other key or
// word. Changes are not written back to the file.
bool ApplyRuntimeOption(PluginConfig &config,
                        std::string const &key,
                        std::string const &value);
// "on" or "off" (or the option's own text); empty for a key that cannot be
// changed this way (or for an empty disabled_actions list).
std::string RuntimeOptionValue(PluginConfig const &config,
                               std::string const &key);
// The same two on the settings in force.
bool SetPluginOption(std::string const &key, std::string const &value);
std::string GetPluginOption(std::string const &key);

// Applies the settings in `text` on top of the defaults. Separate from reading
// the file so the parsing can be tested without one.
PluginConfig ParsePluginConfig(std::wstring const &text);

// Applies `-neuro-<key>=<value>` arguments on top of what the file said. The
// command line wins: it is typed for one launch, while the file is what the
// installation does every time.
//
// The engine takes unknown `-name=value` arguments without complaint, so these
// travel in an ordinary shortcut. Keys are the file's, and '-' is accepted
// where the file writes '_', so -neuro-ws-url and -neuro-ws_url are one thing.
void ApplyCommandLine(PluginConfig &config, std::wstring const &commandLine);

// The config file named by -neuro-config, empty when none is. Read before the
// file itself, because it decides which file that is.
std::wstring CommandLineConfigPath(std::wstring const &commandLine);

// The file the settings came from, for the plugin to report once logging is up.
// Empty when no file was found and none could be written.
std::wstring const &GetPluginConfigSource();

// Whether that file is one this run wrote, rather than one it found. Reported
// with the source, because "created" and "read" are different answers to "where
// did these settings come from".
bool PluginConfigWasCreated();

// An address with a scheme, whoever wrote it down. "127.0.0.1:8000" is what a
// person types, and the SDK cannot connect without a scheme -- it fails with
// nothing to say why. Anything that already names one is left exactly as
// written, including wss:// and whatever a later version wants.
std::string EnsureWsScheme(std::string const &address);

// Whether `name` is blocked by Observer or listed in DisabledActions.
// Compared whole, so "skip" does not match "skip_movie".
bool PluginConfigActionDisabled(PluginConfig const &config, char const *name);
bool PluginConfigActionDisabled(char const *name);

// The full path to a log file, honouring LogDirectory. Creates the directory if
// it is named and missing.
std::wstring ResolveLogPath(wchar_t const *name);

// One line naming this process, written at the top of every log it opens.
//
// Nothing marks a log file as belonging to an instance: the files are told
// apart by their path and nothing else. Point two instances at one directory
// and the second finds the first's log already there, fails to move it aside
// because it is open, and appends into it -- silently. This line is what makes
// that readable afterwards, and it is why the first thing in a log is which
// process, which exe and which config produced it, and which directory that
// config sent the logs to.
std::string GetInstanceBanner();
