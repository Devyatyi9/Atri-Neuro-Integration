#include "PluginConfig.h"

#include "TestMain.h"

namespace {

void ExpectWsUrl(wchar_t const *text, char const *expected) {
	PluginConfig const config = ParsePluginConfig(text);
	ReportCheck(config.WsUrl == expected, __FILE__, __LINE__, "ws_url");
}

void ExpectIndicator(wchar_t const *text, bool expected) {
	PluginConfig const config = ParsePluginConfig(text);
	ReportCheck(config.LinkIndicator == expected, __FILE__, __LINE__,
	            "link_indicator");
}

void ExpectTitleOverlay(wchar_t const *text, bool expected) {
	PluginConfig const config = ParsePluginConfig(text);
	ReportCheck(config.TitleOverlay == expected, __FILE__, __LINE__,
	            "title_overlay");
}

void ExpectNotebook(wchar_t const *text, bool expected) {
	PluginConfig const config = ParsePluginConfig(text);
	ReportCheck(config.Notebook == expected, __FILE__, __LINE__, "notebook");
}

void ExpectFirstRun(wchar_t const *text, FirstRunMode expected) {
	PluginConfig const config = ParsePluginConfig(text);
	ReportCheck(config.FirstRun == expected, __FILE__, __LINE__, "first_run");
}

void ExpectDisabled(wchar_t const *text, char const *expected) {
	PluginConfig const config = ParsePluginConfig(text);
	ReportCheck(config.DisabledActions == expected, __FILE__, __LINE__,
	            "disabled_actions");
}

PluginConfig FromCommandLine(wchar_t const *file, wchar_t const *commandLine) {
	PluginConfig config = ParsePluginConfig(file);
	ApplyCommandLine(config, commandLine);
	return config;
}

}  // namespace

void RunPluginConfigTests() {
	{
		PluginConfig config = ParsePluginConfig(L"");
		CHECK(RuntimeOptionValue(config, "allow_save_delete") == "off");
		CHECK(ApplyRuntimeOption(config, "allow_save_delete", "on"));
		CHECK(config.AllowSaveDelete);
		CHECK(!ApplyRuntimeOption(config, "allow_save_delete", "maybe"));
		CHECK(config.AllowSaveDelete);
		CHECK(!ApplyRuntimeOption(config, "unknown_key", "on"));
		CHECK(RuntimeOptionValue(config, "unknown_key").empty());
	}

	// Comments, CRLF, unknown keys, and last-one-wins overrides.
	ExpectWsUrl(L"", "");
	ExpectWsUrl(L"# ws_url = ws://ignored:1\r\n; ws_url = ws://ignored:2\r\n",
	            "");
	ExpectWsUrl(L"ws_url = ws://127.0.0.1:8001", "ws://127.0.0.1:8001");
	ExpectWsUrl(L"ws_url =", "");
	ExpectWsUrl(L"ws_url = 127.0.0.1:8000", "ws://127.0.0.1:8000");
	ExpectWsUrl(L"ws_url = wss://example.test/neuro", "wss://example.test/neuro");
	ExpectWsUrl(L"future_setting = 1\r\nws_url = 127.0.0.1:8005\r\n",
	            "ws://127.0.0.1:8005");
	ExpectWsUrl(L"ws_url = 127.0.0.1:8001\r\nws_url = 127.0.0.1:8002",
	            "ws://127.0.0.1:8002");

	ReportCheck(EnsureWsScheme("127.0.0.1:8000") == "ws://127.0.0.1:8000",
	            __FILE__, __LINE__, "scheme added");
	ReportCheck(EnsureWsScheme("ws://a") == "ws://a", __FILE__, __LINE__,
	            "scheme kept");
	ReportCheck(EnsureWsScheme("").empty(), __FILE__, __LINE__, "empty kept");

	ExpectIndicator(L"", true);
	ExpectIndicator(L"link_indicator = off", false);
	ExpectIndicator(L"link_indicator = nonsense", true);
	ExpectNotebook(L"", true);
	ExpectNotebook(L"notebook = off", false);
	ExpectNotebook(L"notebook = nonsense", true);
	CHECK(ParsePluginConfig(L"").NotebookStoryGate);
	CHECK(!ParsePluginConfig(L"notebook_story_gate = off").NotebookStoryGate);
	CHECK(ParsePluginConfig(L"").AudioContext);
	CHECK(!ParsePluginConfig(L"audio_context = off").AudioContext);
	CHECK(ParsePluginConfig(L"").AudioContextMusic &&
	      ParsePluginConfig(L"").AudioContextSounds);
	CHECK(!ParsePluginConfig(L"audio_context_music = off").AudioContextMusic);
	CHECK(!ParsePluginConfig(L"audio_context_sounds = off").AudioContextSounds);

	CHECK(ParsePluginConfig(L"").SongLyrics.enabled);
	CHECK(ParsePluginConfig(L"").SongLyrics.language == LyricsLanguage::English);
	CHECK(ParsePluginConfig(L"").SongLyrics.grouping == LyricsGrouping::Stanzas);
	CHECK(!ParsePluginConfig(L"song_lyrics = off").SongLyrics.enabled);
	CHECK(ParsePluginConfig(L"song_lyrics_language = jp").SongLyrics.language ==
	      LyricsLanguage::Japanese);
	CHECK(ParsePluginConfig(L"song_lyrics_language = both").SongLyrics.language ==
	      LyricsLanguage::Both);
	CHECK(
	    ParsePluginConfig(L"song_lyrics_grouping = lines").SongLyrics.grouping ==
	    LyricsGrouping::Lines);
	{
		PluginConfig cfg = ParsePluginConfig(L"");
		CHECK(ApplyRuntimeOption(cfg, "song_lyrics", "off"));
		CHECK(RuntimeOptionValue(cfg, "song_lyrics") == "off");
		CHECK(ApplyRuntimeOption(cfg, "song_lyrics_language", "both"));
		CHECK(RuntimeOptionValue(cfg, "song_lyrics_language") == "both");
		CHECK(ApplyRuntimeOption(cfg, "song_lyrics_grouping", "lines"));
		CHECK(RuntimeOptionValue(cfg, "song_lyrics_grouping") == "lines");
		CHECK(!ApplyRuntimeOption(cfg, "song_lyrics_language", "fr"));
		CHECK(!ApplyRuntimeOption(cfg, "song_lyrics_grouping", "words"));
	}

	CHECK(ParsePluginConfig(L"").VoiceDescriptions);
	CHECK(!ParsePluginConfig(L"voice_descriptions = off").VoiceDescriptions);
	CHECK(ParsePluginConfig(L"").AutoPause.mode == AutoPauseMode::Boundary);
	CHECK(ParsePluginConfig(L"auto_pause = off").AutoPause.mode ==
	      AutoPauseMode::Off);
	CHECK(ParsePluginConfig(L"auto_pause = line").AutoPause.mode ==
	      AutoPauseMode::Line);
	CHECK(ParsePluginConfig(L"auto_pause_min_lines = 6").AutoPause.minLines == 6);
	CHECK(ParsePluginConfig(L"auto_pause_max_lines = 0").AutoPause.maxLines ==
	      12);
	CHECK(ParsePluginConfig(L"auto_pause_wait = 5").AutoPause.waitMs == 5000);
	CHECK(ParsePluginConfig(L"auto_pause_max_wait = 30").AutoPause.maxWaitMs ==
	      30000);
	ExpectTitleOverlay(L"", true);
	ExpectTitleOverlay(L"title_overlay = off", false);

	ExpectFirstRun(L"", FirstRunMode::Auto);
	ExpectFirstRun(L"first_run = apply", FirstRunMode::Apply);
	ExpectFirstRun(L"first_run = skip", FirstRunMode::Skip);
	ExpectFirstRun(L"first_run = nonsense", FirstRunMode::Auto);

	ExpectDisabled(L"", "");
	ExpectDisabled(L"disabled_actions = skip_movie", "skip_movie");
	ExpectDisabled(L"disabled_actions = skip_movie, select_choice",
	               "skip_movie, select_choice");

	// Command-line overrides.
	{
		PluginConfig const config = FromCommandLine(
		    L"ws_url = 127.0.0.1:8000", L"game.exe -neuro-ws-url=127.0.0.1:8005");
		ReportCheck(config.WsUrl == "ws://127.0.0.1:8005", __FILE__, __LINE__,
		            "argument wins");
	}
	{
		PluginConfig const config =
		    FromCommandLine(L"", L"game.exe -neuro-ws_url=127.0.0.1:9000");
		ReportCheck(config.WsUrl == "ws://127.0.0.1:9000", __FILE__, __LINE__,
		            "underscore key");
	}
	{
		PluginConfig const config =
		    FromCommandLine(L"notebook = on", L"game.exe --neuro-notebook=off");
		ReportCheck(!config.Notebook, __FILE__, __LINE__, "double dash");
	}
	{
		PluginConfig const config = FromCommandLine(
		    L"", L"game.exe \"-neuro-disabled-actions=skip_movie, select_choice\"");
		ReportCheck(config.DisabledActions == "skip_movie, select_choice", __FILE__,
		            __LINE__, "quoted value");
	}
	{
		PluginConfig const config = FromCommandLine(
		    L"notebook = on", L"game.exe -fullscreen -neurono=off -other=1");
		ReportCheck(config.Notebook, __FILE__, __LINE__, "foreign args");
	}
	ReportCheck(CommandLineConfigPath(L"game.exe -neuro-config=D:\\a.ini") ==
	                L"D:\\a.ini",
	            __FILE__, __LINE__, "config path");
	ReportCheck(CommandLineConfigPath(L"game.exe").empty(), __FILE__, __LINE__,
	            "no config path");

	// Runtime options and observer mode filtering.
	{
		PluginConfig config = ParsePluginConfig(L"");
		CHECK(RuntimeOptionValue(config, "auto_pause") == "boundary");
		CHECK(ApplyRuntimeOption(config, "auto_pause", "line"));
		CHECK(RuntimeOptionValue(config, "auto_pause") == "line");
		CHECK(ApplyRuntimeOption(config, "auto_pause", "off"));
		CHECK(config.AutoPause.mode == AutoPauseMode::Off);
		CHECK(!ApplyRuntimeOption(config, "auto_pause", "invalid"));
		CHECK(config.AutoPause.mode == AutoPauseMode::Off);

		CHECK(ApplyRuntimeOption(config, "auto_pause_min_lines", "6"));
		CHECK(RuntimeOptionValue(config, "auto_pause_min_lines") == "6");
		CHECK(ApplyRuntimeOption(config, "auto_pause_max_lines", "15"));
		CHECK(RuntimeOptionValue(config, "auto_pause_max_lines") == "15");
		CHECK(ApplyRuntimeOption(config, "auto_pause_wait", "10"));
		CHECK(config.AutoPause.waitMs == 10000);
		CHECK(RuntimeOptionValue(config, "auto_pause_wait") == "10");
		CHECK(ApplyRuntimeOption(config, "auto_pause_max_wait", "45"));
		CHECK(config.AutoPause.maxWaitMs == 45000);
		CHECK(RuntimeOptionValue(config, "auto_pause_max_wait") == "45");
		CHECK(!ApplyRuntimeOption(config, "auto_pause_min_lines", "0"));
		CHECK(!ApplyRuntimeOption(config, "auto_pause_wait", "-3"));
		CHECK(!ApplyRuntimeOption(config, "auto_pause_max_wait", "10s"));

		CHECK(RuntimeOptionValue(config, "title_overlay") == "on");
		CHECK(ApplyRuntimeOption(config, "title_overlay", "off"));
		CHECK(!config.TitleOverlay);
		CHECK(RuntimeOptionValue(config, "title_overlay") == "off");
		CHECK(ApplyRuntimeOption(config, "title_overlay", "on"));
		CHECK(config.TitleOverlay);

		CHECK(RuntimeOptionValue(config, "disabled_actions").empty());
		CHECK(ApplyRuntimeOption(config, "disabled_actions",
		                         " skip_movie, read_backlog "));
		CHECK(RuntimeOptionValue(config, "disabled_actions") ==
		      "skip_movie, read_backlog");
		CHECK(ApplyRuntimeOption(config, "disabled_actions", ""));
		CHECK(RuntimeOptionValue(config, "disabled_actions").empty());

		CHECK(config.Observer == ObserverMode::Off);
		CHECK(RuntimeOptionValue(config, "observer") == "off");
		CHECK(ApplyRuntimeOption(config, "observer", "on"));
		CHECK(config.Observer == ObserverMode::Watch);
		CHECK(RuntimeOptionValue(config, "observer") == "on");
		CHECK(PluginConfigActionDisabled(config, "advance_text"));
		CHECK(PluginConfigActionDisabled(config, "select_choice"));
		CHECK(PluginConfigActionDisabled(config, "answer_dialog"));
		CHECK(!PluginConfigActionDisabled(config, "read_current_line"));
		CHECK(!PluginConfigActionDisabled(config, "read_recent_lines"));
		CHECK(!PluginConfigActionDisabled(config, "check_music"));
		CHECK(!PluginConfigActionDisabled(config, "read_backlog"));
		CHECK(!PluginConfigActionDisabled(config, "read_save_slot"));
		CHECK(!PluginConfigActionDisabled(config, "read_shortcuts"));
		CHECK(!PluginConfigActionDisabled(config, "open_notebook"));
		CHECK(!PluginConfigActionDisabled(config, "write_note"));

		CHECK(ApplyRuntimeOption(config, "observer", "dialogue"));
		CHECK(config.Observer == ObserverMode::Dialogue);
		CHECK(RuntimeOptionValue(config, "observer") == "dialogue");
		CHECK(!PluginConfigActionDisabled(config, "advance_text"));
		CHECK(!PluginConfigActionDisabled(config, "select_choice"));
		CHECK(PluginConfigActionDisabled(config, "open_settings"));
		CHECK(PluginConfigActionDisabled(config, "answer_dialog"));
		config.DisabledActions = "skip_movie, select_choice";
		CHECK(PluginConfigActionDisabled(config, "select_choice"));
		CHECK(!PluginConfigActionDisabled(config, "advance_text"));

		CHECK(ApplyRuntimeOption(config, "observer", "watch"));
		CHECK(config.Observer == ObserverMode::Watch);
		CHECK(!ApplyRuntimeOption(config, "observer", "invalid"));
		CHECK(config.Observer == ObserverMode::Watch);
		CHECK(ApplyRuntimeOption(config, "observer", "off"));
		CHECK(!PluginConfigActionDisabled(config, "advance_text"));

		CHECK(ParsePluginConfig(L"").SpeechMessages == SpeechMessagesMode::On);
		CHECK(ParsePluginConfig(L"speech_messages = off").SpeechMessages ==
		      SpeechMessagesMode::Silent);
		CHECK(ParsePluginConfig(L"speech_messages = silent").SpeechMessages ==
		      SpeechMessagesMode::Silent);
		CHECK(ParsePluginConfig(L"speech_messages = context").SpeechMessages ==
		      SpeechMessagesMode::Context);
		CHECK(ParsePluginConfig(L"speech_messages = bogus").SpeechMessages ==
		      SpeechMessagesMode::On);
		CHECK(RuntimeOptionValue(config, "speech_messages") == "on");
		CHECK(ApplyRuntimeOption(config, "speech_messages", "silent"));
		CHECK(config.SpeechMessages == SpeechMessagesMode::Silent);
		CHECK(RuntimeOptionValue(config, "speech_messages") == "silent");
		CHECK(ApplyRuntimeOption(config, "speech_messages", "context"));
		CHECK(config.SpeechMessages == SpeechMessagesMode::Context);
		CHECK(RuntimeOptionValue(config, "speech_messages") == "context");
		CHECK(ApplyRuntimeOption(config, "speech_messages", "off"));
		CHECK(config.SpeechMessages == SpeechMessagesMode::Silent);
		CHECK(!ApplyRuntimeOption(config, "speech_messages", "invalid"));
		CHECK(config.SpeechMessages == SpeechMessagesMode::Silent);
		CHECK(ApplyRuntimeOption(config, "speech_messages", "on"));
		CHECK(config.SpeechMessages == SpeechMessagesMode::On);

		CHECK(ParsePluginConfig(L"").QuickMenu == QuickMenuMode::Panel);
		CHECK(ParsePluginConfig(L"quick_menu = direct").QuickMenu ==
		      QuickMenuMode::Direct);
		CHECK(ParsePluginConfig(L"quick_menu = flat").QuickMenu ==
		      QuickMenuMode::Direct);
		CHECK(ParsePluginConfig(L"quick_menu = panel").QuickMenu ==
		      QuickMenuMode::Panel);
		CHECK(ParsePluginConfig(L"quick_menu = bogus").QuickMenu ==
		      QuickMenuMode::Panel);
		CHECK(RuntimeOptionValue(config, "quick_menu") == "panel");
		CHECK(ApplyRuntimeOption(config, "quick_menu", "direct"));
		CHECK(config.QuickMenu == QuickMenuMode::Direct);
		CHECK(RuntimeOptionValue(config, "quick_menu") == "direct");
		CHECK(!ApplyRuntimeOption(config, "quick_menu", "invalid"));
		CHECK(config.QuickMenu == QuickMenuMode::Direct);
		CHECK(ApplyRuntimeOption(config, "quick_menu", "panel"));
		CHECK(config.QuickMenu == QuickMenuMode::Panel);
	}
}
