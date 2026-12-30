#include "ScreenBacklog.h"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <mutex>
#include <string>

#include "ActionCommon.h"
#include "ActionJson.h"
#include "ActionProbes.h"
#include "ActionSchemas.h"
#include "ActionSet.h"
#include "ContextPayload.h"
#include "HeardLines.h"
#include "NeuroClient.h"
#include "ParseNumber.h"
#include "ScreenNotebook.h"

namespace {

// Which scroll controls are usable, and which of the two views is showing. The
// screen has one toggle for both views, so only the direction that would change
// something is offered.
constexpr int kFlagPageUp = 1 << 0;
constexpr int kFlagPageDown = 1 << 1;
constexpr int kFlagTop = 1 << 2;
constexpr int kFlagEnd = 1 << 3;
constexpr int kFlagSceneList = 1 << 4;
// The five per-row slots, as three masks above the view flags. They are part of
// the value so that scrolling -- which changes which lines are on screen --
// re-registers and re-describes the numbering.
constexpr int kJumpShift = 5;
constexpr int kVoiceShift = 10;
constexpr int kSaveShift = 15;
constexpr int kSlotMask = 0x1f;
constexpr int kRows = 5;

// How many rows one read away from the screen returns.
constexpr int kHistoryWindow = 20;

// How many polls a scroll is waited on before its rows are given up on.
constexpr int kScrollPolls = 15;

// A scroll whose rows have not been said yet: where the window was when it was
// pressed, and where the last poll found it.
std::mutex g_ScrollMutex;
std::atomic<bool> g_ScrollPending{false};
int g_ScrollFrom = 0;
int g_ScrollLast = 0;
int g_ScrollPolled = 0;

// The two per-line controls. Their numbering is over the lines currently on
// screen, so the slot is re-checked against what is visible at this moment.
void HandleBacklogLineAction(std::string const &id,
                             std::string const &data,
                             char const *action,
                             char const *verb,
                             // 0 jump, 1 replay, 2 keep in the collection
                             int which,
                             char const *okMessage) {
	int number = -1;
	if (!ParseJsonInteger(data, "\"line\"", number) || number < 1 || number > 5) {
		NeuroSendActionResult(
		    id.c_str(), false,
		    (std::string(action) + " requires a \"line\" between 1 and 5.")
		        .c_str());
		return;
	}
	int const slot = number - 1;

	std::string const tag(action);
	if (!ProbeStateIs("backlog", (tag + " state").c_str())) {
		NeuroSendActionResult(id.c_str(), false,
		                      "That only works while the backlog is open.");
		return;
	}
	BacklogLineButtons buttons;
	if (!ProbeBacklogLineButtons(buttons)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "Cannot tell which lines are on screen right now.");
		return;
	}
	int const mask = which == 0   ? buttons.jumpMask
	                 : which == 1 ? buttons.voiceMask
	                              : buttons.saveMask;
	if ((mask & (1 << slot)) == 0) {
		NeuroSendActionResult(id.c_str(), false,
		                      which == 0 ? "That line cannot be jumped to."
		                                 : "That line has no voice.");
		return;
	}
	// Hover first, the way the row is reached with a cursor: the preview is the
	// only thing on screen that says which line this is, and the confirmation
	// that follows does not name it.
	if (which == 0) {
		DispatchBacklogLineButton("showJumpView", slot, (tag + " hover").c_str());
		Sleep(kHoverPreviewMs);
	}
	if (!DispatchBacklogLineButton(verb, slot, (tag + " dispatch").c_str())) {
		// Read before the press below, which would overwrite it.
		bool const busy = LastPressWasBusy();
		// Leaving a preview up over a press that never happened would be a lie
		// about what is selected.
		if (which == 0) {
			DispatchBacklogLineButton("hideJumpView", slot,
			                          (tag + " unhover").c_str());
		}
		NeuroSendActionResult(
		    id.c_str(), false,
		    busy ? kPressStillRunning : "That line did not respond.");
		return;
	}
	// The question before a jump is a setting: with it off the jump has already
	// happened, and saying a dialog is waiting would send her to answer nothing.
	if (which == 0) {
		if (!WaitForScreen(
		        [&]() { return ProbeDialogVisible((tag + " asked").c_str()); },
		        kDialogSettleMs)) {
			ScreenNotebook::NoteJump();
			NeuroSendActionResult(id.c_str(), true, "Went back there.");
			return;
		}
	}
	NeuroSendActionResult(id.c_str(), true, okMessage);
}

// Whether the backlog is listing scenes rather than lines. Read from the same
// caption the mode switch toggles, so it answers for what is on screen rather
// than for what was last asked for.
bool SceneListIsShowing() {
	int flags = 0;
	return ProbeBacklogButtons(flags) && (flags & kFlagSceneList) != 0;
}

// The number a row is printed under. The probes number by the history, which is
// what reading a distant part of it should say; when the reply is about the
// rows on screen it has to be the row instead, because that is what
// jump_to_line and its neighbours take.
std::string RowNumber(std::string const &printed, int rowBase) {
	if (rowBase <= 0) {
		return printed;
	}
	int index = 0;
	if (!ParseIntToken(printed, index)) {
		return printed;
	}
	return std::to_string(index - rowBase);
}

// One scene per line, by its name in the game's own words.
bool AppendSceneRows(std::string &message,
                     int first,
                     int rows,
                     int rowBase,
                     int language) {
	std::string window;
	if (!ProbeSceneWindow(first, rows, language, window) || window.empty()) {
		return false;
	}
	size_t start = 0;
	while (start < window.size()) {
		size_t const lineEnd = window.find('\n', start);
		std::string const row =
		    window.substr(start, lineEnd == std::string::npos ? std::string::npos
		                                                      : lineEnd - start);
		start = lineEnd == std::string::npos ? window.size() : lineEnd + 1;
		size_t const firstTab = row.find('\t');
		size_t const secondTab = firstTab == std::string::npos
		                             ? std::string::npos
		                             : row.find('\t', firstTab + 1);
		if (secondTab == std::string::npos) {
			continue;
		}
		std::string const title = row.substr(secondTab + 1);
		message += "\n" + RowNumber(row.substr(0, firstTab), rowBase) + ") ";
		// A scene the game has no name for is still worth listing: it is a place
		// jump_to_line can go, and saying nothing about it would hide it.
		message += HasVisibleCharacters(title) ? title : "(untitled)";
	}
	return true;
}

// With "recall" off, rows sent to her recently are only counted off.
bool AppendLineRows(std::string &message,
                    int first,
                    int rows,
                    int rowBase,
                    int language,
                    bool recall) {
	std::string window;
	if (!ProbeHistoryWindow(first, rows, language, window) || window.empty()) {
		return false;
	}
	size_t start = 0;
	// The run of heard rows not yet written out.
	std::string heardFrom;
	std::string heardTo;
	auto const closeRun = [&]() {
		if (heardFrom.empty()) {
			return;
		}
		message += "\n" + heardFrom;
		if (heardTo != heardFrom) {
			message += "-" + heardTo;
		}
		message += ") sent to you recently";
		heardFrom.clear();
	};
	while (start < window.size()) {
		size_t const lineEnd = window.find('\n', start);
		std::string const row =
		    window.substr(start, lineEnd == std::string::npos ? std::string::npos
		                                                      : lineEnd - start);
		start = lineEnd == std::string::npos ? window.size() : lineEnd + 1;
		size_t const firstTab = row.find('\t');
		size_t const secondTab = firstTab == std::string::npos
		                             ? std::string::npos
		                             : row.find('\t', firstTab + 1);
		size_t const thirdTab = secondTab == std::string::npos
		                            ? std::string::npos
		                            : row.find('\t', secondTab + 1);
		size_t const fourthTab = thirdTab == std::string::npos
		                             ? std::string::npos
		                             : row.find('\t', thirdTab + 1);
		if (fourthTab == std::string::npos) {
			continue;
		}
		std::string const speaker =
		    row.substr(firstTab + 1, secondTab - firstTab - 1);
		bool const hasVoice = row[secondTab + 1] == '1';
		std::string const printed = RowNumber(row.substr(0, firstTab), rowBase);
		if (!recall && HeardStoryLines().Has(
		                   row.substr(thirdTab + 1, fourthTab - thirdTab - 1))) {
			if (heardFrom.empty()) {
				heardFrom = printed;
			}
			heardTo = printed;
			continue;
		}
		closeRun();
		message += "\n" + printed + ") ";
		if (HasVisibleCharacters(speaker)) {
			message += speaker + ": ";
		}
		message += row.substr(fourthTab + 1);
		// Handed over now, so scrolling back and forth does not repeat it. The
		// original wording is not: the line in her own language is still new.
		if (language != 0) {
			HeardStoryLines().Remember(
			    row.substr(thirdTab + 1, fourthTab - thirdTab - 1));
		}
		// Marks the lines jump_to_line and replay_backlog_voice can act on once
		// they are scrolled into view.
		if (hasVoice) {
			message += " [voiced]";
		}
	}
	closeRun();
	return true;
}

void HandleReadBacklogAction(std::string const &id, std::string const &data) {
	if (!ProbeStateIs("backlog", "read_backlog state")) {
		NeuroSendActionResult(id.c_str(), false,
		                      "That only works while the backlog is open.");
		return;
	}
	int total = 0;
	// The count of what is being listed, not of the history behind it: in the
	// scene list one entry stands for a whole scene.
	if (!ProbeBacklogBlockCount(total) || total <= 0) {
		NeuroSendActionResult(id.c_str(), false, "The history is not readable.");
		return;
	}

	int number = 0;
	bool const hasFrom = ParseJsonInteger(data, "\"from\"", number);
	if (hasFrom && (number < 1 || number > total)) {
		NeuroSendActionResult(
		    id.c_str(), false,
		    ("\"from\" must be between 1 and " + std::to_string(total) + ".")
		        .c_str());
		return;
	}

	// Without "from", exactly the rows on screen, numbered the way they are
	// numbered there. The per-line actions take that number and nothing else, so
	// a reply that used the history numbering would answer in figures none of
	// them accept. With "from" the history numbering is right instead: those
	// lines are somewhere else entirely, and the reply says so.
	int windowFirst = 0;
	int windowRows = 0;
	bool const onScreen =
	    !hasFrom && ProbeBacklogWindowRange(windowFirst, windowRows);
	int const first = hasFrom                  ? number - 1
	                  : onScreen               ? windowFirst
	                  : total > kHistoryWindow ? total - kHistoryWindow
	                                           : 0;
	int const rows = onScreen ? windowRows : kHistoryWindow;
	int const rowBase = onScreen ? windowFirst : 0;

	// The backlog shows either the lines said or the scenes visited, and the
	// same action has to answer for whichever is on screen.
	bool const scenes = SceneListIsShowing();
	std::string message = scenes ? "Scenes" : "Lines";
	if (onScreen) {
		message += " on screen, out of " + std::to_string(total) + ":";
	} else {
		int const last = first + rows < total ? first + rows : total;
		message += " " + std::to_string(first + 1) + " to " + std::to_string(last) +
		           " of " + std::to_string(total) + ", not on screen:";
	}
	int const language = ParseReadLanguage(data);
	int full = 0;
	ParseJsonBoolean(data, "\"full\"", full);
	bool const read =
	    scenes ? AppendSceneRows(message, first, rows, rowBase, language)
	           // Rows on screen are read in full: the row actions are chosen by
	           // what they say.
	           : AppendLineRows(
	                 message, first, rows, rowBase, language,
	                 onScreen || full == 1 || ParseReadLanguage(data) == 0);
	if (!read) {
		NeuroSendActionResult(id.c_str(), false,
		                      scenes ? "Could not read those scenes."
		                             : "Could not read those lines.");
		return;
	}
	NeuroSendActionResult(id.c_str(), true, message.c_str());
}

// Presses a scroll control. The rows it brings up follow from the poll, once
// the list has come to rest: that takes longer than a result should.
void HandleScroll(std::string const &id,
                  std::string const &data,
                  char const *action,
                  char const *button,
                  char const *okMessage,
                  char const *failMessage) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(
		    id.c_str(), false,
		    (std::string(action) + " does not accept arguments.").c_str());
		return;
	}
	std::string const tag(action);
	int before = 0;
	int count = 0;
	bool const known = ProbeBacklogWindowRange(before, count);
	bool const ok = ProbeStateIs("backlog", (tag + " state").c_str()) &&
	                ProbeScreenButtonReady(button, (tag + " button").c_str()) &&
	                DispatchScreenButton(button, (tag + " dispatch").c_str());
	AnswerPress(id, ok, okMessage, failMessage);
	if (ok && known) {
		std::lock_guard<std::mutex> lock(g_ScrollMutex);
		g_ScrollFrom = before;
		g_ScrollLast = before;
		g_ScrollPolled = 0;
		g_ScrollPending.store(true, std::memory_order_release);
	}
}

void HandleOpenBacklogAction(std::string const &id, std::string const &data) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "open_backlog does not accept arguments.");
		return;
	}

	// The screen opens a frame or two later: the click returns while the state
	// is still "game", and the poll picks up "backlog" on a later tick. Nothing
	// here waits for it -- the result says what was pressed, not what arrived.
	bool const ok = ProbeStateIs("game", "open_backlog state") &&
	                ProbeQuickMenuButtonReady("log", "open_backlog button") &&
	                DispatchQuickMenuButton("log", "open_backlog dispatch");
	if (!ok) {
		if (AnswerGreyedByMode(id, "log")) {
			return;
		}
		// One state covers both of the backlog's views: switching to the scene
		// list leaves it "backlog". Which view is showing still has to be said --
		// from the scene list the lines are not on screen, and "already open"
		// alone would be true and useless.
		if (ProbeStateIs("backlog", "open_backlog already")) {
			NeuroSendActionResult(
			    id.c_str(), false,
			    SceneListIsShowing()
			        ? "The backlog is open on its scene list. Switch to the lines "
			          "with show_backlog_lines."
			        : "The backlog is already open.");
			return;
		}
		NeuroSendActionResult(id.c_str(), false,
		                      "Opening the backlog is unavailable.");
		return;
	}
	NeuroSendActionResult(id.c_str(), true,
	                      "Opened the backlog of earlier lines.");
}

// The numbers of the rows a mask marks, as "1, 3, 4".
std::string RowList(int mask) {
	std::string list;
	for (int slot = 0; slot < kRows; ++slot) {
		if ((mask & (1 << slot)) != 0) {
			list += (list.empty() ? "" : ", ") + std::to_string(slot + 1);
		}
	}
	return list;
}

// The bound on `from` is the length of the history, and the schema is the only
// place the server can learn it -- otherwise a randomised value gets refused by
// the handler instead of never being sent.
std::string ReadBacklogSchema(int historyTotal) {
	return std::string(
	           "{\"type\":\"object\",\"properties\":{\"from\":"
	           "{\"type\":\"integer\",\"minimum\":1,"
	           "\"maximum\":") +
	       std::to_string(historyTotal) +
	       "},\"language\":{\"type\":\"string\","
	       "\"enum\":[\"displayed\",\"japanese\"]},"
	       "\"full\":{\"type\":\"boolean\"}},"
	       "\"additionalProperties\":false}";
}

}  // namespace

namespace ScreenBacklog {

bool Handle(std::string const &id,
            std::string const &name,
            std::string const &data) {
	if (name == "backlog_page_up") {
		HandleScroll(id, data, "backlog_page_up", "pageup",
		             "Scrolled the backlog up.",
		             "The backlog is already at the top.");
	} else if (name == "backlog_page_down") {
		HandleScroll(id, data, "backlog_page_down", "pagedown",
		             "Scrolled the backlog down.",
		             "The backlog is already at the bottom.");
	} else if (name == "backlog_top") {
		HandleScroll(id, data, "backlog_top", "top", "Jumped back in the backlog.",
		             "There is nothing further back.");
	} else if (name == "backlog_end") {
		HandleScroll(id, data, "backlog_end", "end",
		             "Jumped forward in the backlog.",
		             "There is nothing further forward.");
	} else if (name == "show_scene_list") {
		HandleScreenButtonAction(id, data, "show_scene_list", "backlog", "modechg",
		                         "Switched to the scene list.",
		                         "Cannot switch the backlog view.");
	} else if (name == "show_backlog_lines") {
		HandleScreenButtonAction(id, data, "show_backlog_lines", "backlog",
		                         "modechg", "Switched back to the lines.",
		                         "Cannot switch the backlog view.");
	} else if (name == "jump_to_line") {
		// Deliberately not "that line": the same control lists whole scenes in
		// scene mode, and the result would then name the wrong thing.
		HandleBacklogLineAction(id, data, "jump_to_line", "jump", 0,
		                        "Asked to go back there; confirm or cancel the "
		                        "dialog.");
	} else if (name == "save_backlog_voice") {
		HandleBacklogLineAction(id, data, "save_backlog_voice", "vsave", 2,
		                        "Opened the voice collection to keep that line.");
	} else if (name == "replay_backlog_voice") {
		HandleBacklogLineAction(id, data, "replay_backlog_voice", "vreplay", 1,
		                        "Replaying that line.");
	} else if (name == "read_backlog") {
		HandleReadBacklogAction(id, data);
	} else if (name == "open_backlog") {
		HandleOpenBacklogAction(id, data);
	} else {
		return false;
	}
	return true;
}

void PollScroll() {
	if (!g_ScrollPending.load(std::memory_order_acquire)) {
		return;
	}
	int first = 0;
	int count = 0;
	bool const haveRange = ProbeBacklogWindowRange(first, count);
	bool rested = false;
	{
		std::lock_guard<std::mutex> lock(g_ScrollMutex);
		if (!g_ScrollPending.load(std::memory_order_relaxed)) {
			return;
		}
		if (!haveRange || ++g_ScrollPolled > kScrollPolls) {
			g_ScrollPending.store(false, std::memory_order_release);
			return;
		}
		// Moving until two polls in a row find it in the same place.
		rested = first != g_ScrollFrom && first == g_ScrollLast;
		g_ScrollLast = first;
		if (!rested) {
			return;
		}
		g_ScrollPending.store(false, std::memory_order_release);
	}
	if (!NeuroIsReady()) {
		return;
	}
	std::string rows = "Backlog rows now on screen:";
	bool const read = SceneListIsShowing()
	                      ? AppendSceneRows(rows, first, count, first, -1)
	                      : AppendLineRows(rows, first, count, first, -1, false);
	if (read) {
		NeuroSendContext(rows.c_str(), false);
	}
}

void ForgetScroll() {
	std::lock_guard<std::mutex> lock(g_ScrollMutex);
	g_ScrollPending.store(false, std::memory_order_release);
}

void SendEnteringContext() {
	g_ScrollPending.store(false, std::memory_order_release);
	int total = 0;
	if (ProbeBacklogBlockCount(total) && total > 0) {
		// Named for what is on screen: the backlog opens on whichever mode it
		// was left in, so "lines" is not a safe assumption.
		char const *const held = SceneListIsShowing() ? " scenes" : " lines";
		// What read_backlog does is its own description's business; saying it
		// again here told her the same thing twice on every visit.
		SendScreenAnnouncement("The backlog is open. It holds " +
		                       std::to_string(total) + held + ".");
	}
}

void AppendActions(ActionSet &set, int payload) {
	set.add("go_back", "Close the backlog and return to the game.",
	        kGoBackSchema);

	int historyTotal = 0;
	if (ProbeBacklogBlockCount(historyTotal) && historyTotal > 0) {
		// The flags already say which mode is showing, so the description says
		// what the action will actually return rather than always promising
		// lines.
		bool const sceneList = (payload & kFlagSceneList) != 0;
		char const *const what = sceneList ? " scenes" : " lines";
		char const *const where =
		    sceneList ? " in all. Without \"from\" it reads the scenes on "
		                "screen, numbered as the row actions take them. With "
		                "\"from\" it reads up to 20 anywhere in the list; the "
		                "row actions reach those only after scrolling to them."
		              : " in all. Without \"from\" it reads the lines on "
		                "screen, numbered as the row actions take them. With "
		                "\"from\" it reads up to 20 anywhere in the history, "
		                "leaving out lines sent to you recently unless \"full\" is "
		                "true; the row actions reach those only after scrolling to "
		                "them.";
		set.add("read_backlog",
		        set.keep("Read the backlog: " + std::to_string(historyTotal) +
		                 std::string(what) + where),
		        set.keep(ReadBacklogSchema(historyTotal)));
	}

	if ((payload & kFlagPageUp) != 0) {
		set.add("backlog_page_up", "Scroll the backlog up one page.",
		        kBacklogPageUpSchema);
	}
	if ((payload & kFlagPageDown) != 0) {
		set.add("backlog_page_down", "Scroll the backlog down one page.",
		        kBacklogPageDownSchema);
	}
	if ((payload & kFlagTop) != 0) {
		set.add("backlog_top",
		        "Jump back to the previous scene break in the backlog, or to its "
		        "start.",
		        kBacklogTopSchema);
	}
	if ((payload & kFlagEnd) != 0) {
		set.add("backlog_end",
		        "Jump forward to the next scene break in the backlog, or to its "
		        "end.",
		        kBacklogEndSchema);
	}
	bool const sceneList = (payload & kFlagSceneList) != 0;
	if (sceneList) {
		set.add("show_backlog_lines",
		        "Switch the backlog back to the list of lines.",
		        kShowBacklogLinesSchema);
	} else {
		set.add("show_scene_list", "Switch the backlog to the scene list.",
		        kShowSceneListSchema);
	}

	// The numbering is window-relative, so it is spelled out in the description
	// each time rather than left for Neuro to infer: after a scroll the same
	// number is a different line.
	int const jumpMask = (payload >> kJumpShift) & kSlotMask;
	int const voiceMask = (payload >> kVoiceShift) & kSlotMask;
	int const saveMask = (payload >> kSaveShift) & kSlotMask;
	// The window shows four or five rows depending on where it sits, so the
	// range stops at the highest row that is actually there.
	int highest = 0;
	for (int slot = 0; slot < kRows; ++slot) {
		if (((jumpMask | voiceMask | saveMask) & (1 << slot)) != 0) {
			highest = slot + 1;
		}
	}

	std::string const jumpList = RowList(jumpMask);
	if (!jumpList.empty()) {
		// In scene mode the same control jumps to whole scenes, so the wording
		// follows the list that is actually showing.
		set.add("jump_to_line",
		        set.keep(std::string("Go back to one of the ") +
		                 (sceneList ? "scenes" : "lines") +
		                 " on screen, numbered from the top. Available now: " +
		                 jumpList + ". May ask for confirmation first."),
		        set.keep(BoundedIntSchema("line", highest)));
	}
	std::string const saveList = RowList(saveMask);
	if (!saveList.empty()) {
		// In the scene list a row is the record the scene opens with, so the
		// voice on it belongs to that first line rather than to anything the
		// row shows. Saying so is the difference between an odd offer and a
		// wrong one.
		set.add("save_backlog_voice",
		        set.keep(std::string("Keep a row's voice in the collection, rows "
		                             "numbered from the top") +
		                 (sceneList ? " -- in the scene list that is the voice of "
		                              "the line each scene opens with"
		                            : "") +
		                 ". Available now: " + saveList + "."),
		        set.keep(BoundedIntSchema("line", highest)));
	}
	std::string const voiceList = RowList(voiceMask);
	if (!voiceList.empty()) {
		set.add("replay_backlog_voice",
		        set.keep(std::string("Replay a row's voice, rows numbered from "
		                             "the top") +
		                 (sceneList ? " -- in the scene list that is the voice of "
		                              "the line each scene opens with"
		                            : "") +
		                 ". Available now: " + voiceList + "."),
		        set.keep(BoundedIntSchema("line", highest)));
	}
}

bool ReadPayload(int &payload) {
	int flags = 0;
	BacklogLineButtons buttons;
	if (!ProbeBacklogButtons(flags) || !ProbeBacklogLineButtons(buttons)) {
		return false;
	}
	payload = flags | (buttons.jumpMask << kJumpShift) |
	          (buttons.voiceMask << kVoiceShift) |
	          (buttons.saveMask << kSaveShift);
	return true;
}

}  // namespace ScreenBacklog
