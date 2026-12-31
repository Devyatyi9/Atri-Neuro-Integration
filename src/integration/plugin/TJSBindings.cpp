#include "TJSBindings.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

#pragma warning(push)
#pragma warning(disable : 26495)
#include "tp_stub.h"
#pragma warning(pop)

#include "ncbind.hpp"

#include "ActionRouter.h"
#include "AssetMedia.h"
#include "AudioContext.h"
#include "AutoPause.h"
#include "ConnectionIndicator.h"
#include "ContextPayload.h"
#include "HeardLines.h"
#include "Logging.h"
#include "NeuroClient.h"
#include "ParseNumber.h"
#include "PluginConfig.h"
#include "PluginLifecycle.h"
#include "ScreenNotebook.h"
#include "SongLyrics.h"
#include "TJSExecutor.h"
#include "TitleOverlay.h"
#include "UtfConversion.h"
#include "VoiceDescriptions.h"

namespace {

// Loaded once on the asset thread; read afterwards without further table
// mutations (DescribeMusic is const and may be called from the poll thread).
AudioContext g_AudioContext;
std::atomic<bool> g_AudioTableLoaded(false);
SongLyrics g_SongLyrics;
std::atomic<bool> g_SongLyricsLoaded(false);
VoiceDescriptions g_VoiceDescriptions;
std::atomic<bool> g_VoiceTableLoaded(false);
std::atomic<bool> g_ResetFlatVoiceRequested(false);
bool g_FirstRunChecked = false;
bool g_ExitHookInstalled = false;

std::wstring ExeDirectory() {
	wchar_t exe[MAX_PATH] = {};
	DWORD const length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
	std::wstring path(exe, length);
	std::size_t const slash = path.find_last_of(L"\\/");
	return slash == std::wstring::npos ? std::wstring()
	                                   : path.substr(0, slash + 1);
}

std::wstring ResolveFromExe(std::wstring const &path) {
	if (path.size() >= 2 && path[1] == L':') {
		return path;
	}
	if (!path.empty() && (path[0] == L'\\' || path[0] == L'/')) {
		return path;
	}
	return ExeDirectory() + path;
}

std::string ReadAssetText(wchar_t const *name) {
	std::wstring const path = ExeDirectory() + L"neuro-assets\\" + name;

	std::string text;
	HANDLE const file =
	    CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
	                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file != INVALID_HANDLE_VALUE) {
		LARGE_INTEGER size = {};
		if (GetFileSizeEx(file, &size) && size.QuadPart > 0 &&
		    size.QuadPart < (1 << 20)) {
			text.resize(static_cast<size_t>(size.QuadPart));
			DWORD read = 0;
			if (!ReadFile(file, &text[0], static_cast<DWORD>(text.size()), &read,
			              nullptr)) {
				read = 0;
			}
			text.resize(read);
		}
		CloseHandle(file);
	}
	if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) {
		text.erase(0, 3);
	}
	return text;
}

void ReadAudioContextTable() {
	if (!GetPluginConfig().AudioContext) {
		return;
	}
	g_AudioContext.LoadTable(ReadAssetText(L"tsv\\audio_context.tsv"));
	g_AudioContext.SetKinds(GetPluginConfig().AudioContextMusic,
	                        GetPluginConfig().AudioContextSounds);
	g_AudioTableLoaded.store(true, std::memory_order_release);
	Log(("[Audio] table: " + std::to_string(g_AudioContext.RowCount()) +
	     " row(s)\n")
	        .c_str());
}

void ReadSongLyricsTables() {
	g_SongLyrics.LoadTrack("op", ReadAssetText(L"tsv\\op.tsv"));
	g_SongLyrics.LoadTrack("ed", ReadAssetText(L"tsv\\ed.tsv"));
	g_SongLyrics.LoadTrack("ed_short1", ReadAssetText(L"tsv\\ed_short1.tsv"));
	g_SongLyrics.LoadTrack("ed_short_voonly",
	                       ReadAssetText(L"tsv\\ed_short_voonly.tsv"));
	g_SongLyrics.LoadTrack("ed_voonly", ReadAssetText(L"tsv\\ed_voonly.tsv"));
	g_SongLyrics.AddAlias("op_short", "op");
	g_SongLyrics.AddAlias("ed_short2", "ed");
	g_SongLyrics.Configure(GetPluginConfig().SongLyrics);
	g_SongLyricsLoaded.store(true, std::memory_order_release);
	Log(("[Lyrics] tracks: " + std::to_string(g_SongLyrics.TrackCount()) + "\n")
	        .c_str());
}

void ReadVoiceDescriptionTable() {
	if (!GetPluginConfig().VoiceDescriptions) {
		return;
	}
	g_VoiceDescriptions.LoadTable(ReadAssetText(L"tsv\\voice_descriptions.tsv"));
	g_VoiceDescriptions.LoadFirstLines(
	    ReadAssetText(L"tsv\\voice_first_lines.tsv"));
	g_VoiceDescriptions.LoadFlatLines(
	    ReadAssetText(L"tsv\\voice_flat_lines.tsv"));
	g_VoiceTableLoaded.store(true, std::memory_order_release);
	Log(("[Voice] table: " + std::to_string(g_VoiceDescriptions.RowCount()) +
	     " row(s)\n")
	        .c_str());
}

std::string DescribedSpeaker(std::string const &file,
                             std::string const &speaker,
                             std::string const &lineKey) {
	if (!g_VoiceTableLoaded.load(std::memory_order_acquire)) {
		return speaker;
	}
	if (g_ResetFlatVoiceRequested.exchange(false, std::memory_order_acq_rel)) {
		g_VoiceDescriptions.ResetFlat();
	}
	return g_VoiceDescriptions.Speaker(file, speaker, lineKey);
}

std::string DescribedReplayedSpeaker(std::string const &file,
                                     std::string const &speaker) {
	if (!g_VoiceTableLoaded.load(std::memory_order_acquire)) {
		return speaker;
	}
	return g_VoiceDescriptions.ReplayedSpeaker(file, speaker);
}

bool ReadVoiceLine(tTJSVariant **param,
                   int &length,
                   std::string &name,
                   std::string &text) {
	length = static_cast<int>(static_cast<tTVInteger>(*param[0]));
	ttstr const wideName = *param[1];
	ttstr const wideText = *param[2];
	return Utf16ToUtf8(wideName.c_str(), wideName.GetLen(), name) &&
	       Utf16ToUtf8(wideText.c_str(), wideText.GetLen(), text);
}

tjs_error TJS_INTF_METHOD NeuroGetVersion(tTJSVariant *result,
                                          tjs_int numparams,
                                          tTJSVariant **param,
                                          iTJSDispatch2 *objthis) {
	if (result) {
		*result = (tTVInteger)102;
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroMountAssets(tTJSVariant *result,
                                           tjs_int numparams,
                                           tTJSVariant **param,
                                           iTJSDispatch2 *objthis) {
	bool const ok = MountAssetMedia();
	if (result) {
		*result = (tTVInteger)(ok ? 1 : 0);
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroOption(tTJSVariant *result,
                                      tjs_int numparams,
                                      tTJSVariant **param,
                                      iTJSDispatch2 *objthis) {
	if (numparams < 1 || !param) {
		return TJS_E_BADPARAMCOUNT;
	}
	std::string key;
	std::string value;
	ttstr const wideKey = *param[0];
	Utf16ToUtf8(wideKey.c_str(), wideKey.GetLen(), key);
	bool refused = false;
	if (numparams > 1) {
		ttstr const wideValue = *param[1];
		Utf16ToUtf8(wideValue.c_str(), wideValue.GetLen(), value);
		refused = !SetPluginOption(key, value);
		if (!refused) {
			Log(("[Config] " + key + " = " + value + "\n").c_str());
			g_AudioContext.SetKinds(GetPluginConfig().AudioContextMusic,
			                        GetPluginConfig().AudioContextSounds);
			if (g_SongLyricsLoaded.load(std::memory_order_acquire)) {
				g_SongLyrics.Configure(GetPluginConfig().SongLyrics);
			}
			if (key == "auto_pause" &&
			    GetPluginConfig().AutoPause.mode == AutoPauseMode::Off) {
				GetAutoPause().Reset();
			}
			if (key == "title_overlay") {
				TitleOverlay::ApplyConfig();
			}
			if (!GetPluginConfig().Notebook) {
				ScreenNotebook::Close();
			}
			if (key.compare(0, 11, "song_lyrics") != 0 &&
			    key.compare(0, 10, "auto_pause") != 0) {
				RebuildActionSet();
			}
		}
	}
	if (result) {
		std::string const now = refused ? std::string() : GetPluginOption(key);
		std::wstring wideNow;
		*result = Utf8ToUtf16(now.c_str(), now.size(), wideNow)
		              ? ttstr(wideNow.c_str())
		              : ttstr(TJS_W(""));
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroBeginExitShutdown(tTJSVariant *result,
                                                 tjs_int numparams,
                                                 tTJSVariant **param,
                                                 iTJSDispatch2 *objthis) {
	ShutdownPluginWorkers();
	if (result) {
		*result = (tTVInteger)1;
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroConnectClient(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *objthis) {
	std::string url;
	if (numparams > 0 && param && param[0]) {
		if (param[0]->Type() != tvtString) {
			if (result) {
				*result = (tTVInteger)0;
			}
			return TJS_S_OK;
		}
		ttstr value = *param[0];
		if (!Utf16ToUtf8(value.c_str(), value.GetLen(), url) ||
		    url.find('\0') != std::string::npos) {
			if (result) {
				*result = (tTVInteger)0;
			}
			return TJS_S_OK;
		}
	}
	bool const started =
	    NeuroConnect(url.empty() ? nullptr : url.c_str(), nullptr);
	if (result) {
		*result = (tTVInteger)(started ? 1 : 0);
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroDisconnectClient(tTJSVariant *result,
                                                tjs_int numparams,
                                                tTJSVariant **param,
                                                iTJSDispatch2 *objthis) {
	// Non-blocking: joining the poll thread here would deadlock any in-flight
	// ExecuteTJSSync waiting on this thread.
	NeuroRequestDisconnect();
	if (result) {
		*result = (tTVInteger)1;
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroClientConnected(tTJSVariant *result,
                                               tjs_int numparams,
                                               tTJSVariant **param,
                                               iTJSDispatch2 *objthis) {
	if (result) {
		*result = (tTVInteger)(NeuroIsConnected() ? 1 : 0);
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroClientReady(tTJSVariant *result,
                                           tjs_int numparams,
                                           tTJSVariant **param,
                                           iTJSDispatch2 *objthis) {
	if (result) {
		*result = (tTVInteger)(NeuroIsReady() ? 1 : 0);
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroSyncNotebookUnlock(tTJSVariant *result,
                                                  tjs_int numparams,
                                                  tTJSVariant **param,
                                                  iTJSDispatch2 *objthis) {
	if (numparams >= 1) {
		ScreenNotebook::SetUnlocked(static_cast<int>(param[0]->AsInteger()));
	}
	if (result) {
		*result = (tTVInteger)1;
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroSendContextFromTJS(tTJSVariant *result,
                                                  tjs_int numparams,
                                                  tTJSVariant **param,
                                                  iTJSDispatch2 *objthis) {
	if (numparams < 1 || !param || !param[0]) {
		return TJS_E_BADPARAMCOUNT;
	}
	ttstr monitorOutput = *param[0];
	if (monitorOutput.IsEmpty()) {
		if (result) {
			*result = (tTVInteger)0;
		}
		return TJS_S_OK;
	}
	std::string utf8Output;
	if (!Utf16ToUtf8(monitorOutput.c_str(), monitorOutput.GetLen(), utf8Output) ||
	    utf8Output.empty()) {
		if (result) {
			*result = (tTVInteger)0;
		}
		return TJS_S_OK;
	}

	LogTagFile(utf8Output.c_str());
	ScreenNotebook::NoteMonitorOutput(utf8Output);
	if (utf8Output.find("[restore] ") != std::string::npos) {
		g_VoiceDescriptions.ResetFlat();
		g_ResetFlatVoiceRequested.store(false, std::memory_order_release);
	}
	if (g_SongLyricsLoaded.load(std::memory_order_acquire)) {
		g_SongLyrics.ObserveMonitor(utf8Output);
	}

	static ToldLines told;
	bool const ready = NeuroIsReady();
	std::string heard;
	if (GetPluginConfig().AudioContext &&
	    g_AudioTableLoaded.load(std::memory_order_acquire)) {
		g_AudioContext.SetListening(ready);
		heard = g_AudioContext.Describe(utf8Output);
	}
	if (ready) {
		ContextPayload payload = BuildContextPayload(utf8Output, told);
		if (!heard.empty()) {
			payload.message =
			    payload.message.empty() ? heard : heard + "\n" + payload.message;
		}
		if (!payload.Empty() &&
		    NeuroSendContext(payload.message.c_str(), payload.silent)) {
			for (std::string const &line : payload.lines) {
				HeardStoryLines().Remember(line);
			}
		}
	}
	if (result) {
		*result = (tTVInteger)1;
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroVoiceStarted(tTJSVariant *result,
                                            tjs_int numparams,
                                            tTJSVariant **param,
                                            iTJSDispatch2 *objthis) {
	if (numparams < 3 || !param) {
		return TJS_E_BADPARAMCOUNT;
	}
	int length = 0;
	std::string name;
	std::string text;
	if (!ReadVoiceLine(param, length, name, text)) {
		return TJS_S_OK;
	}
	std::string file;
	if (numparams > 3) {
		ttstr const wideFile = *param[3];
		Utf16ToUtf8(wideFile.c_str(), wideFile.GetLen(), file);
	}
	std::string key;
	if (numparams > 4) {
		ttstr const wideKey = *param[4];
		Utf16ToUtf8(wideKey.c_str(), wideKey.GetLen(), key);
	}
	int language = -1;
	if (numparams > 5 && param[5] && param[5]->Type() != tvtVoid) {
		language = static_cast<int>(static_cast<tTVInteger>(*param[5]));
	}
	if (!NeuroIsReady()) {
		return TJS_S_OK;
	}
	bool sent = false;
	SpeechMessagesMode const speechMode = GetPluginConfig().SpeechMessages;
	if (speechMode == SpeechMessagesMode::On) {
		SpokenLine const line = DescribeSpokenLine(name, text);
		sent = NeuroSendSpeechStarted(
		    DescribedSpeaker(file, line.speaker, key).c_str(), line.text.c_str(),
		    length, true);
	} else {
		if (HasVisibleCharacters(name)) {
			name = DescribedSpeaker(file, name, key);
		}
		bool const silent = speechMode != SpeechMessagesMode::Context;
		sent = NeuroSendContext(DescribeDialogue(name, text).c_str(), silent);
	}
	if (sent) {
		HeardStoryLines().Remember(key, language);
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroVoiceStopped(tTJSVariant *result,
                                            tjs_int numparams,
                                            tTJSVariant **param,
                                            iTJSDispatch2 *objthis) {
	bool const drawing =
	    numparams > 0 && param && static_cast<tTVInteger>(*param[0]) != 0;
	NeuroSendSpeechEnded(drawing);
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroLineShown(tTJSVariant *result,
                                         tjs_int numparams,
                                         tTJSVariant **param,
                                         iTJSDispatch2 *objthis) {
	NeuroReleaseSpeechEnd();
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroVoiceReplayed(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *objthis) {
	if (numparams < 3 || !param) {
		return TJS_E_BADPARAMCOUNT;
	}
	if (GetPluginConfig().SpeechMessages != SpeechMessagesMode::On) {
		return TJS_S_OK;
	}
	int length = 0;
	std::string name;
	std::string text;
	if (!ReadVoiceLine(param, length, name, text)) {
		return TJS_S_OK;
	}
	std::string file;
	if (numparams > 3 && param[3] && param[3]->Type() != tvtVoid) {
		ttstr const wideFile = *param[3];
		Utf16ToUtf8(wideFile.c_str(), wideFile.GetLen(), file);
	}
	SpokenLine const line = DescribeSpokenLine(text.empty() ? "" : name, text);
	NeuroSendSpeechStarted(DescribedReplayedSpeaker(file, line.speaker).c_str(),
	                       line.text.c_str(), length, false);
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroAutoPauseAsk(tTJSVariant *result,
                                            tjs_int numparams,
                                            tTJSVariant **param,
                                            iTJSDispatch2 *objthis) {
	if (numparams < 2 || !param) {
		return TJS_E_BADPARAMCOUNT;
	}
	bool const voiced = static_cast<tTVInteger>(*param[0]) != 0;
	tTVInteger const next = *param[1];
	bool const hold =
	    NeuroIsConnected() &&
	    GetAutoPause().LineEnded(GetPluginConfig().AutoPause, voiced,
	                             next < 0    ? AutoPause::Next::Unknown
	                             : next == 0 ? AutoPause::Next::Unvoiced
	                                         : AutoPause::Next::Voiced,
	                             GetTickCount64());
	if (result) {
		*result = (tTVInteger)(hold ? 1 : 0);
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroAutoPauseHolding(tTJSVariant *result,
                                                tjs_int numparams,
                                                tTJSVariant **param,
                                                iTJSDispatch2 *objthis) {
	if (result) {
		*result = (tTVInteger)(GetAutoPause().Holding(GetTickCount64()) ? 1 : 0);
	}
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroAutoPauseDrop(tTJSVariant *result,
                                             tjs_int numparams,
                                             tTJSVariant **param,
                                             iTJSDispatch2 *objthis) {
	GetAutoPause().Release(GetTickCount64());
	return TJS_S_OK;
}

tjs_error TJS_INTF_METHOD NeuroExecFile(tTJSVariant *result,
                                        tjs_int numparams,
                                        tTJSVariant **param,
                                        iTJSDispatch2 *objthis) {
	if (numparams < 1 || param[0]->Type() != tvtString) {
		if (result) {
			*result = TJS_W("error: filename required");
		}
		return TJS_S_OK;
	}
	ttstr filename = *param[0];
	std::wstring const resolved = ResolveFromExe(filename.c_str());
	FILE *f = _wfopen(resolved.c_str(), L"rb");
	if (!f) {
		if (result) {
			*result = ttstr(L"error: cannot open '") + filename + L"'";
		}
		return TJS_S_OK;
	}
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f);
		if (result) {
			*result = TJS_W("error: cannot seek file");
		}
		return TJS_S_OK;
	}
	long const size = ftell(f);
	if (size < 0 || fseek(f, 0, SEEK_SET) != 0) {
		fclose(f);
		if (result) {
			*result = TJS_W("error: cannot read file size");
		}
		return TJS_S_OK;
	}

	std::vector<char> buf(static_cast<size_t>(size) + 1);
	size_t const got = fread(buf.data(), 1, static_cast<size_t>(size), f);
	buf[got] = 0;
	fclose(f);

	char const *utf8Data = buf.data();
	size_t utf8Len = got;
	if (utf8Len >= 3 && static_cast<unsigned char>(utf8Data[0]) == 0xEF &&
	    static_cast<unsigned char>(utf8Data[1]) == 0xBB &&
	    static_cast<unsigned char>(utf8Data[2]) == 0xBF) {
		utf8Data += 3;
		utf8Len -= 3;
	}

	std::wstring wideCode;
	if (!Utf8ToUtf16(utf8Data, utf8Len, wideCode) ||
	    wideCode.find(L'\0') != std::wstring::npos) {
		if (result) {
			*result = TJS_W("error: file is not valid UTF-8");
		}
		return TJS_S_OK;
	}

	tTJSVariant execResult;
	TVPExecuteExpression(ttstr(wideCode.c_str()), &execResult);
	if (result) {
		*result = execResult;
	}
	return TJS_S_OK;
}

void RetryFirstRunIfReady() {
	if (g_FirstRunChecked) {
		return;
	}
	FirstRunMode const mode = GetPluginConfig().FirstRun;
	if (mode == FirstRunMode::Skip) {
		g_FirstRunChecked = true;
		return;
	}
	if (mode == FirstRunMode::Apply) {
		std::string cleared;
		ExecuteTJSSync(
		    L"(function(){ if (typeof kag != 'Object' || typeof "
		    L"kag.sflags != 'Object') return 0;"
		    L" kag.sflags.neuroFirstRunApplied = false; return 1; })()",
		    &cleared, 5000, TJSExecMode::Expression);
	}
	std::string answer;
	if (!ExecuteTJSSync(
	        L"Neuro.execFile('neuro-assets/install/first_run.tjs', 1)", &answer,
	        5000, TJSExecMode::Expression) ||
	    (answer != "1" && answer != "2")) {
		return;
	}
	g_FirstRunChecked = true;
	if (answer == "2") {
		if (mode == FirstRunMode::Auto) {
			ScreenNotebook::SetAsideNotebooks();
		}
		NoteFirstRunDetected();
	}
}

void SyncNotebookUnlock() {
	static bool read = false;
	if (!read) {
		std::string answer;
		if (!ExecuteTJSSync(
		        L"(function(){ if (typeof kag != 'Object' || typeof kag.sflags != "
		        L"'Object') return -1; var v = kag.sflags.neuroNotebookUnlocked;"
		        L" return v === void ? 0 : +v; })()",
		        &answer, 5000, TJSExecMode::Expression)) {
			return;
		}
		int unlocked = 0;
		if (!ParseWholeInt(answer, unlocked) || unlocked < 0) {
			return;
		}
		read = true;
		ScreenNotebook::SetUnlocked(unlocked);
	}
	int const books = ScreenNotebook::UnlockToSave();
	if (books == 0) {
		return;
	}
	wchar_t code[256] = {};
	swprintf(code, 256,
	         L"(function(){ if (typeof kag.saveSystemVariables != 'Object') "
	         L"return 0; kag.sflags.neuroNotebookUnlocked = %d; "
	         L"kag.saveSystemVariables(); return 1; })()",
	         books);
	std::string saved;
	if (ExecuteTJSSync(code, &saved, 5000, TJSExecMode::Expression) &&
	    saved == "1") {
		ScreenNotebook::SetUnlocked(books);
	}
}

// Polls screens that dispatch no scenario tags (Extra and movies) for audio.
void PollTaglessScreen() {
	std::string polled;
	ExecuteTJSSync(
	    L"(function(){ var extra = typeof SystemHook != 'undefined' && "
	    L"SystemHook.currentState == 'cgmode'; "
	    L"var movie = typeof kag != 'undefined' && typeof kag.isMoviePlaying "
	    L"!= 'undefined' && kag.isMoviePlaying(); "
	    L"if (!extra && !movie) return 0; "
	    L"var data = typeof global.__cm_poll == 'Object' "
	    L"? global.__cm_poll() "
	    L": global.Neuro.execFile('neuro-assets/context_monitor.tjs', 1); "
	    L"if (data != '') global.Neuro.sendContextFromTJS(data); "
	    L"return 1; })()",
	    &polled, 5000, TJSExecMode::Expression);
}

void PollSongLyrics() {
	if (!g_SongLyricsLoaded.load(std::memory_order_acquire) ||
	    !g_SongLyrics.NeedsPosition()) {
		return;
	}
	std::string posText;
	if (!ExecuteTJSSync(
	        L"(function(){ return typeof global.__cm_audioPosition == "
	        L"'Object' ? global.__cm_audioPosition() : -1; })()",
	        &posText, 5000, TJSExecMode::Expression) ||
	    posText.empty()) {
		return;
	}
	int posMs = -1;
	if (!ParseWholeInt(posText, posMs)) {
		return;
	}
	std::string const line = g_SongLyrics.Advance(posMs, NeuroIsReady());
	if (!line.empty()) {
		NeuroSendContext(line.c_str(), true);
	}
}

void TellUnheardAudio() {
	if (!GetPluginConfig().AudioContext ||
	    !g_AudioTableLoaded.load(std::memory_order_acquire) || !NeuroIsReady()) {
		return;
	}
	g_AudioContext.SetListening(true);
	std::string const heard = g_AudioContext.Describe(std::string());
	if (!heard.empty()) {
		NeuroSendContext(heard.c_str(), true);
	}
}

tjs_error TJS_INTF_METHOD NeuroUpkeep(tTJSVariant *result,
                                      tjs_int numparams,
                                      tTJSVariant **param,
                                      iTJSDispatch2 *objthis) {
	RefreshActionState();
	RetryInstallExitHookIfReady();
	RetryFirstRunIfReady();
	SyncNotebookUnlock();
	PollTaglessScreen();
	TellUnheardAudio();
	PollSongLyrics();
	ConnectionIndicator::Update(NeuroIsConnected());
	if (result) {
		*result = (tTVInteger)1;
	}
	return TJS_S_OK;
}

}  // namespace

void LoadAssetTables() {
	ReadAudioContextTable();
	ReadSongLyricsTables();
	ReadVoiceDescriptionTable();
}

std::string DescribeMusicTrack(std::string const &bgm,
                               bool playing,
                               std::string const &movie) {
	if (!GetPluginConfig().AudioContext || !GetPluginConfig().AudioContextMusic ||
	    !g_AudioTableLoaded.load(std::memory_order_acquire)) {
		return std::string();
	}
	return g_AudioContext.DescribeMusic(bgm, playing, movie);
}

void ResetFlatVoiceState() {
	g_ResetFlatVoiceRequested.store(true, std::memory_order_release);
}

tjs_error TJS_INTF_METHOD NeuroTitleOverlayTransition(tTJSVariant *result,
                                                      tjs_int numparams,
                                                      tTJSVariant **param,
                                                      iTJSDispatch2 *objthis) {
	(void)numparams;
	(void)param;
	(void)objthis;
	auto const &config = GetPluginConfig();
	bool const withSound = config.AudioContext && config.AudioContextSounds;
	char const *const message =
	    withSound
	        ? "With a soft airy shimmer of particles over a warm, calm chord "
	          "blending into the title music, the title screen portrait "
	          "dissolves from Atri into you."
	        : "The title screen portrait dissolves from Atri into you.";
	bool const sent = NeuroSendContext(message, true);
	if (result) {
		*result = sent ? 1 : 0;
	}
	return TJS_S_OK;
}

NCB_ATTACH_FUNCTION(getVersion, Neuro, NeuroGetVersion);
NCB_ATTACH_FUNCTION(mountAssets, Neuro, NeuroMountAssets);
NCB_ATTACH_FUNCTION(beginExitShutdown, Neuro, NeuroBeginExitShutdown);
NCB_ATTACH_FUNCTION(connect, Neuro, NeuroConnectClient);
NCB_ATTACH_FUNCTION(disconnect, Neuro, NeuroDisconnectClient);
NCB_ATTACH_FUNCTION(isConnected, Neuro, NeuroClientConnected);
NCB_ATTACH_FUNCTION(isReady, Neuro, NeuroClientReady);
NCB_ATTACH_FUNCTION(sendContextFromTJS, Neuro, NeuroSendContextFromTJS);
NCB_ATTACH_FUNCTION(titleOverlayTransition, Neuro, NeuroTitleOverlayTransition);
NCB_ATTACH_FUNCTION(voiceStarted, Neuro, NeuroVoiceStarted);
NCB_ATTACH_FUNCTION(voiceStopped, Neuro, NeuroVoiceStopped);
NCB_ATTACH_FUNCTION(lineShown, Neuro, NeuroLineShown);
NCB_ATTACH_FUNCTION(voiceReplayed, Neuro, NeuroVoiceReplayed);
NCB_ATTACH_FUNCTION(autoPauseAsk, Neuro, NeuroAutoPauseAsk);
NCB_ATTACH_FUNCTION(autoPauseHolding, Neuro, NeuroAutoPauseHolding);
NCB_ATTACH_FUNCTION(autoPauseDrop, Neuro, NeuroAutoPauseDrop);
NCB_ATTACH_FUNCTION(option, Neuro, NeuroOption);
NCB_ATTACH_FUNCTION(execFile, Neuro, NeuroExecFile);
NCB_ATTACH_FUNCTION(syncNotebookUnlock, Neuro, NeuroSyncNotebookUnlock);
NCB_ATTACH_FUNCTION(upkeep, Neuro, NeuroUpkeep);

void RetryInstallExitHookIfReady() {
	if (g_ExitHookInstalled) {
		return;
	}
	std::string ready;
	bool const executed = ExecuteTJSSync(
	    L"(function(){ return typeof MyYesNoDialogLayer == 'Object' && "
	    L"typeof MyYesNoDialog != 'undefined'; })()",
	    &ready, 5000, TJSExecMode::Expression);
	if (!executed || ready != "1") {
		return;
	}
	std::string installed;
	bool const installExecuted = ExecuteTJSSync(
	    L"(function(){ "
	    L"MyYesNoDialogLayer.onItemClick = function(itemName) { "
	    L"var result = itemName == 'yes' || itemName.indexOf('\\x306f\\x3044') "
	    L">= 0; "
	    L"if (result && MyYesNoDialog.currentTextPart == 'AskExit') { "
	    L"global.Neuro.beginExitShutdown(); "
	    L"} "
	    L"return result; "
	    L"}; "
	    L"return typeof MyYesNoDialogLayer.onItemClick == 'Object'; "
	    L"})()",
	    &installed, 5000, TJSExecMode::Expression);
	if (!installExecuted || installed != "1") {
		return;
	}
	g_ExitHookInstalled = true;
}

void RegisterTJSBindings() {
	iTJSDispatch2 *const neuro = TJSCreateDictionaryObject();
	if (neuro) {
		if (!TVPRegisterGlobalObject(TJS_W("Neuro"), neuro)) {
			Log("[Bindings] could not register the Neuro object\n");
		}
		neuro->Release();
	}
	ncbAutoRegister::AllRegist();
	RetryInstallExitHookIfReady();
}

void UnregisterTJSBindings() {
	ncbAutoRegister::AllUnregist();
	TVPRemoveGlobalObject(TJS_W("Neuro"));
	g_ExitHookInstalled = false;
}
