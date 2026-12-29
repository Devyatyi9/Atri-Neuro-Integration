#include "ScreenTitle.h"

#include <windows.h>

#include <atomic>
#include <string>

#include "ActionCommon.h"
#include "ActionJson.h"
#include "ActionProbes.h"
#include "ActionSchemas.h"
#include "ActionSet.h"
#include "Logging.h"
#include "NeuroClient.h"
#include "TJSExecutor.h"
#include "TitleOverlay.h"

namespace {

// The three conditional entries, kept as two flags each: the game expresses
// "not now" two different ways, and the difference decides what is offered.
// Continue and Extra are drawn greyed out until they apply, so they are offered
// and refused on press with the reason; the True End is not drawn at all until
// it is unlocked, so it is not offered.
constexpr int kFlagShowsContinue = 1 << 0;
constexpr int kFlagCanContinue = 1 << 1;
constexpr int kFlagShowsExtra = 1 << 2;
constexpr int kFlagCanOpenExtra = 1 << 3;
constexpr int kFlagShowsTrueEnd = 1 << 4;
// Her picture over the second background: offered only where it can appear.
constexpr int kFlagOverlay = 1 << 5;

// Continue leaves the title behind, but not at once: the scene loads for a
// moment while the screen still reads as the title. Without this the refresh
// would re-register the title set over an action already on its way.
std::atomic<bool> g_ContinueInFlight(false);
std::atomic<ULONGLONG> g_ContinueStartedAt(0);
constexpr ULONGLONG kContinueTimeoutMs = 5000;
std::atomic<bool> g_ObserverAnnounced(false);

// Result messages are what Neuro reads back, so each handler says which step
// refused rather than only that the action failed.
void HandleContinueAction(std::string const &id, std::string const &data) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "continue_game does not accept arguments.");
		return;
	}
	if (g_ContinueInFlight.exchange(true, std::memory_order_acq_rel)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "Continue is already being started.");
		return;
	}
	g_ContinueStartedAt.store(GetTickCount64(), std::memory_order_release);

	// Title screen, a suspend-save tagged "continue", and the button itself
	// visible and dispatchable.
	bool const ok = ProbeStateIs("title", "continue state") &&
	                ProbeCanContinue("continue canContinue") &&
	                ProbeScreenButtonReady("cont", "continue button") &&
	                DispatchScreenButton("cont", "continue dispatch");
	if (!ok) {
		g_ContinueInFlight.store(false, std::memory_order_release);
		// The button is on the title whether or not it can be used, so this is
		// the ordinary answer for pressing a greyed-out entry, not an edge case.
		NeuroSendActionResult(
		    id.c_str(), false,
		    LastPressWasBusy()
		        ? kPressStillRunning
		        : "Continue is greyed out: there is no game in progress yet.");
		return;
	}
	NeuroSendActionResult(id.c_str(), true, "Continue started.");
}

void HandleStartNewGameAction(std::string const &id, std::string const &data) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "start_new_game does not accept arguments.");
		return;
	}
	bool const ok = ProbeStateIs("title", "start_new_game state") &&
	                ProbeScreenButtonReady("start", "start_new_game button") &&
	                DispatchScreenButton("start", "start_new_game dispatch");
	AnswerPress(id, ok, "Started a new game.",
	            "Starting a new game is unavailable.");
}

void HandleStartTrueEndAction(std::string const &id, std::string const &data) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "start_true_end does not accept arguments.");
		return;
	}
	bool const ok = ProbeStateIs("title", "start_true_end state") &&
	                ProbeScreenButtonReady("tend", "start_true_end button") &&
	                DispatchScreenButton("tend", "start_true_end dispatch");
	AnswerPress(id, ok, "Started the true end route.",
	            "Starting the true end is unavailable.");
}

void HandleExitGameAction(std::string const &id, std::string const &data) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "exit_game does not accept arguments.");
		return;
	}
	if (!ProbeStateIs("title", "exit_game state")) {
		NeuroSendActionResult(id.c_str(), false,
		                      "That only works on the title screen.");
		return;
	}
	// Read before the request: with the question switched off the game is gone
	// a moment after it, and nothing can be asked of it then.
	bool const asks = ProbeAsksBefore("askExit", "exit_game asks");
	if (!DispatchExitRequest("exit_game dispatch")) {
		NeuroSendActionResult(id.c_str(), false, "Quitting is unavailable.");
		return;
	}
	if (!asks) {
		NeuroSendActionResult(id.c_str(), true, "The game is quitting.");
		return;
	}
	if (!WaitForScreen([]() { return ProbeDialogVisible("exit_game asked"); },
	                   kDialogSettleMs)) {
		NeuroSendActionResult(id.c_str(), false, "The game did not ask to quit.");
		return;
	}
	NeuroSendActionResult(id.c_str(), true,
	                      "Asked to quit. Confirm or cancel the dialog.");
}

// Its own handler rather than the shared button one, because that one answers a
// wrong screen and a greyed-out button with the same sentence -- and the button
// is greyed out for a reason worth naming, while being on the screen already is
// not a refusal about the button at all.
void HandleOpenExtraAction(std::string const &id, std::string const &data) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "open_extra does not accept arguments.");
		return;
	}
	if (!ProbeStateIs("title", "open_extra state")) {
		if (ProbeStateIs("cgmode", "open_extra already")) {
			NeuroSendActionResult(id.c_str(), false,
			                      "The Extra screen is already open.");
			return;
		}
		NeuroSendActionResult(id.c_str(), false,
		                      "That only works on the title screen.");
		return;
	}
	bool const ok = ProbeScreenButtonReady("extra", "open_extra button") &&
	                DispatchScreenButton("extra", "open_extra dispatch");
	AnswerPress(id, ok, "Opened the Extra screen.",
	            "Extra is greyed out: it is not unlocked yet.");
}

void HandleOpenLoadAction(std::string const &id, std::string const &data) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "open_load does not accept arguments.");
		return;
	}

	// Two routes to the same screen, each through the control the player would
	// use: the title screen carries its own Load button, and during play it is
	// the one on the quick menu bar. Which one applies is decided by the state,
	// not by trying both.
	bool ok = false;
	if (ProbeStateIs("title", "open_load state")) {
		ok = ProbeScreenButtonReady("load", "open_load title button") &&
		     DispatchScreenButton("load", "open_load title dispatch");
	} else if (ProbeStateIs("game", "open_load state")) {
		ok = ProbeQuickMenuButtonReady("load", "open_load bar button") &&
		     DispatchQuickMenuButton("load", "open_load bar dispatch");
	}
	if (!ok) {
		if (AnswerGreyedByMode(id, "load")) {
			return;
		}
		if (ProbeStateIs("load", "open_load already")) {
			NeuroSendActionResult(id.c_str(), false,
			                      "The load screen is already open.");
			return;
		}
		// The save list and the voice collection are the same screen on another
		// tab, not another screen, and the way across is switch_tab. Saying
		// "unavailable" here would send her looking for a broken Load button
		// while the list is in front of her.
		if (ProbeStateIs("save", "open_load elsewhere") ||
		    ProbeStateIs("voice", "open_load elsewhere")) {
			NeuroSendActionResult(
			    id.c_str(), false,
			    "This screen is open on another tab. Reach the load list with "
			    "switch_tab.");
			return;
		}
		NeuroSendActionResult(id.c_str(), false,
		                      "Opening the load screen is unavailable.");
		return;
	}
	NeuroSendActionResult(id.c_str(), true, "Opened the load screen.");
}

void HandleOpenSettingsAction(std::string const &id, std::string const &data) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "open_settings does not accept arguments.");
		return;
	}

	// From the title the settings screen has its own button; during play it is
	// reached through the quick menu bar. Same destination, different control.
	if (ProbeStateIs("title", "open_settings title state")) {
		bool const viaTitle =
		    ProbeScreenButtonReady("option", "open_settings title button") &&
		    DispatchScreenButton("option", "open_settings title dispatch");
		NeuroSendActionResult(id.c_str(), viaTitle,
		                      viaTitle ? "Opened the settings screen."
		                               : "Opening the settings screen is "
		                                 "unavailable.");
		return;
	}

	// The bar has to be out before its Option button is pressed: the button
	// reports visible/enabled even while retracted, so without that check the
	// settings screen could open with nothing on screen having been pressed.
	// Pressing the bar's own control rather than calling SystemAction.option()
	// is what keeps the action visible; same destination either way.
	bool const ok = ProbeStateIs("game", "open_settings state") &&
	                ProbeQuickMenuButtonReady("option", "open_settings button") &&
	                DispatchQuickMenuButton("option", "open_settings dispatch");
	if (!ok) {
		if (AnswerGreyedByMode(id, "option")) {
			return;
		}
		// Asked only once the press has not happened, so an ordinary opening
		// costs nothing. Being there already is not the same failure as a
		// control that would not respond, and answering both the same way sends
		// her looking for a broken button that is working fine.
		if (ProbeStateIsSettingsScreen("open_settings already")) {
			NeuroSendActionResult(id.c_str(), false,
			                      "The settings screen is already open.");
			return;
		}
		NeuroSendActionResult(id.c_str(), false,
		                      "Opening the settings menu is unavailable.");
		return;
	}
	NeuroSendActionResult(id.c_str(), true, "Opened the settings menu.");
}

// The same switch as a click on the picture, so what she does is what a player
// would see happen.
void HandleSwitchPortraitAction(std::string const &id,
                                std::string const &data) {
	if (!IsEmptyJsonObject(data)) {
		NeuroSendActionResult(id.c_str(), false,
		                      "switch_portrait does not accept arguments.");
		return;
	}
	if (!GetPluginConfig().TitleOverlay) {
		NeuroSendActionResult(id.c_str(), false,
		                      "The title overlay is turned off.");
		return;
	}
	if (!ProbeStateIs("title", "switch_portrait state")) {
		NeuroSendActionResult(id.c_str(), false,
		                      "That only works on the title screen.");
		return;
	}
	std::string answer;
	if (!ExecuteTJSSync(L"typeof global.neuroTitleOverlay == 'Object' ? "
	                    L"global.neuroTitleOverlay.toggle() : 'missing'",
	                    &answer, 5000, TJSExecMode::Expression)) {
		NeuroSendActionResult(id.c_str(), false, "Switching the picture failed.");
		return;
	}
	if (answer == "shown") {
		NeuroSendActionResult(id.c_str(), true,
		                      "The title screen now shows your picture.");
	} else if (answer == "hidden") {
		NeuroSendActionResult(id.c_str(), true,
		                      "The title screen shows the original picture again.");
	} else if (answer == "busy") {
		NeuroSendActionResult(
		    id.c_str(), false,
		    "The picture is still changing. Try again in a moment.");
	} else {
		Log(("[Action] switch_portrait: " + answer + "\n").c_str());
		NeuroSendActionResult(id.c_str(), false,
		                      "The picture cannot be switched right now.");
	}
}

}  // namespace

namespace ScreenTitle {

bool Handle(std::string const &id,
            std::string const &name,
            std::string const &data) {
	if (name == "continue_game") {
		HandleContinueAction(id, data);
	} else if (name == "start_new_game") {
		HandleStartNewGameAction(id, data);
	} else if (name == "start_true_end") {
		HandleStartTrueEndAction(id, data);
	} else if (name == "open_load") {
		HandleOpenLoadAction(id, data);
	} else if (name == "open_settings") {
		HandleOpenSettingsAction(id, data);
	} else if (name == "open_extra") {
		HandleOpenExtraAction(id, data);
	} else if (name == "exit_game") {
		HandleExitGameAction(id, data);
	} else if (name == "switch_portrait") {
		HandleSwitchPortraitAction(id, data);
	} else {
		return false;
	}
	return true;
}

void AppendActions(ActionSet &set, int payload) {
	// The picture first: it is not a menu button but it fills half the screen.
	if ((payload & kFlagOverlay) != 0) {
		set.add("switch_portrait",
		        "Switch the title screen picture between yourself and the "
		        "original Atri.",
		        kSwitchPortraitSchema);
	}
	// In the order the buttons sit on screen, so the set reads like the menu it
	// mirrors, with the conditional entries in their own places rather than
	// appended at the end.
	if ((payload & kFlagShowsTrueEnd) != 0) {
		set.add("start_true_end", "Start the True End route from the beginning.",
		        kStartTrueEndSchema);
	}
	if ((payload & kFlagShowsContinue) != 0) {
		set.add("continue_game", "Continue the current game.", kContinueGameSchema);
	}
	set.add("start_new_game", "Start a new game from the beginning.",
	        kStartNewGameSchema);
	set.add("open_load", "Open the load screen to pick a saved game.",
	        kOpenLoadSchema);
	set.add("open_settings", "Open the settings screen.", kOpenSettingsSchema);
	if ((payload & kFlagShowsExtra) != 0) {
		set.add("open_extra",
		        "Open the Extra screen: the picture gallery and the music list.",
		        kOpenExtraSchema);
	}
	set.add("exit_game", "Quit the game. May ask for confirmation first.",
	        kExitGameSchema);
}

void SendEnteringContext(int payload) {
	// Not silent: the menu becoming usable is the moment there is finally
	// something to do. The greyed-out entries are named rather than left to be
	// discovered by pressing them -- they are registered because they are on
	// screen, and only this says they cannot be used yet.
	std::string message = "The main menu is ready.";
	if ((payload & kFlagShowsContinue) != 0 &&
	    (payload & kFlagCanContinue) == 0) {
		message += " Continue is greyed out: there is no game in progress yet.";
	}
	if ((payload & kFlagShowsExtra) != 0 && (payload & kFlagCanOpenExtra) == 0) {
		message += " Extra is greyed out: it is not unlocked yet.";
	}
	ObserverMode const observer = GetPluginConfig().Observer;
	if (observer != ObserverMode::Off &&
	    !g_ObserverAnnounced.exchange(true, std::memory_order_acq_rel)) {
		message +=
		    observer == ObserverMode::Dialogue
		        ? " Observer mode (dialogue) is on in the plugin config: you "
		          "can advance dialogue and make story choices while the player "
		          "handles menus and settings."
		        : " Observer mode is on in the plugin config: you are watching "
		          "along while the player controls the game.";
	}
	// Only on the way back from the game, when the picture is shown again: the
	// player can switch it too, which is worth her knowing to mention.
	if (observer == ObserverMode::Off && TitleOverlay::TakeReturnHint() &&
	    (payload & kFlagOverlay) != 0) {
		message +=
		    " switch_portrait is available here now. The player can also switch "
		    "the picture by clicking it.";
	}
	// Where Continue would pick up is deliberately not said. Hovering the button
	// draws a preview, and that preview carries a picture of the scene with
	// "Continue" and "SAVE DATA" over it -- the chapter and the date are in the
	// save record, not on the screen. Reading them out would be reminding her of
	// the game rather than describing it, which is the line this whole surface
	// keeps.
	SendScreenAnnouncement(message);
}

int ReadPayload(ScreenSnapshot const &screen, bool &ready) {
	// Readiness is the Load button: it is on the title screen whether or not
	// there is anything to continue or unlock.
	ready = screen.titleReady;
	int payload = 0;
	if (screen.titleShowsContinue)
		payload |= kFlagShowsContinue;
	if (screen.titleCanContinue)
		payload |= kFlagCanContinue;
	if (screen.titleShowsExtra)
		payload |= kFlagShowsExtra;
	if (screen.titleCanOpenExtra)
		payload |= kFlagCanOpenExtra;
	if (screen.titleShowsTrueEnd)
		payload |= kFlagShowsTrueEnd;
	if (screen.titleOverlay && GetPluginConfig().TitleOverlay)
		payload |= kFlagOverlay;
	return payload;
}

void NoteRefresh(bool onTitle) {
	if (!g_ContinueInFlight.load(std::memory_order_acquire)) {
		return;
	}
	bool const timedOut =
	    GetTickCount64() - g_ContinueStartedAt.load(std::memory_order_acquire) >=
	    kContinueTimeoutMs;
	if (onTitle && !timedOut) {
		return;
	}
	g_ContinueInFlight.store(false, std::memory_order_release);
	Log(onTitle ? "[Action] Continue transition timed out\n"
	            : "[Action] Continue transition completed\n");
}

}  // namespace ScreenTitle
