#include "ActionRouter.h"

#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_set>

#include "ActionCommon.h"
#include "ActionProbes.h"
#include "ActionSet.h"
#include "Logging.h"
#include "NeuroClient.h"
#include "ScreenBacklog.h"
#include "ScreenGallery.h"
#include "ScreenMenu.h"
#include "ScreenNotebook.h"
#include "ScreenPlay.h"
#include "ScreenSlots.h"
#include "ScreenTitle.h"
#include "TJSBindings.h"
#include "TitleOverlay.h"

namespace {

std::mutex g_ActionIdsMutex;
std::deque<std::string> g_ActionIds;
std::unordered_set<std::string> g_ActionIdSet;
constexpr size_t kMaxRememberedActionIds = 256;

// An action of Neuro's is being answered right now. The server takes one
// action at a time and refuses a force while a result is still owed, so a force
// waits for this to clear.
std::atomic<bool> g_ActionInFlight(false);

// Counts changes of screen. A modal lasts from one change to the next.
std::atomic<unsigned int> g_ScreenEpisode(1);

// The episode whose modal needs no force any more: one has gone out for it, or
// it has been answered. One each, because the modal is still drawn for a moment
// after the answer and a force sent then has nothing to ask.
//
// A force does not carry over to the next episode. Leaving the screen
// unregisters its actions and the server may drop the force with them, so
// holding the next one back for an answer could hold it for good.
std::atomic<unsigned int> g_ForcedEpisode(0);

// When the current screen episode started, used to delay forcing modals that
// the player opened by hand rather than Neuro.
std::atomic<ULONGLONG> g_EpisodeEnteredMs(0);

// Deadline until which a newly appearing modal is treated as opened by Neuro's
// own action and forced immediately.
std::atomic<ULONGLONG> g_NeuroModalUntilMs(0);

constexpr ULONGLONG kNeuroModalWindowMs = 3000;
constexpr ULONGLONG kManualModalForceDelayMs = 8000;

bool ActionMayOpenModal(std::string const &name) {
	return name == "load_save" || name == "save_game" ||
	       name == "open_edit_menu" || name == "edit_erase" ||
	       name == "choose_destination" || name == "jump_to_line" ||
	       name == "return_to_title" || name == "exit_game" ||
	       name == "quick_load" || name == "previous_scene" ||
	       name == "next_scene" || name == "start_new_game" ||
	       name == "save_voice_to_slot" || name == "answer_dialog";
}

// Kind in the high half, payload in the low half. Sharing one half lets a
// payload reach a kind constant, which registers the wrong screen entirely.
std::atomic<long long> g_SyncedCapabilityState(-1);
// The kind alone, for the places that ask "am I already on this screen" without
// caring about the payload.
int SyncedCapabilityKind();
long long CapabilityKey(int kind, int payload) {
	return (static_cast<long long>(kind) << 32) |
	       static_cast<unsigned int>(payload);
}
// Kinds fit in these bits; the notebook's open state sits above them, so it
// re-registers the set without changing which screen the key names.
constexpr long long kCapabilityKindMask = 0xFFFF;
constexpr int kNotebookKeyShift = 48;
// The voice collection's two modes, in the same way. No kind has both.
constexpr int kVoiceKeepingKeyShift = 48;
// Whether the "still starting up" notice reached the server. It cannot simply
// be sent once on entering the loading state, because that happens before the
// SDK connects.
std::atomic<bool> g_TitleLoadingNoticeSent(false);
// One-time hint sent after first-run setup lands and the game reaches the
// title screen (or story), telling Neuro what lives on the settings screen.
std::atomic<bool> g_FirstRunHintPending(false);
// The same problem for the first-run language screen, which comes up in the
constexpr int kCapabilityStateUnknown = -1;
// The screen Neuro was last told about. Unlike the synced state it survives a
// reconnect, because what she was told survives it too.
std::atomic<int> g_AnnouncedKind(kCapabilityStateUnknown);
// The title screen. What it offers lives in ScreenTitle; only its identity
// is needed here.
constexpr int kCapabilityStateTitle = 0;
constexpr int kCapabilityStateMenu = 2;
// Startup and the title screen are distinct capability states. The plugin
// initialises long before the title exists -- splashes run for roughly 24s --
// so registering continue_game at init advertised an action that was certain to
// fail for that whole window, and an autonomous engine does call it (observed
// in Gary: randy dispatched continue_game on its own). This state carries no
// actions and explains the wait through context instead.
constexpr int kCapabilityStateTitleLoading = 3;
// A confirmation dialog is modal: nothing else can succeed while it is up, so
// it gets its own state carrying only the answer action.
constexpr int kCapabilityStateDialog = 4;
// The story. What it offers lives in ScreenPlay; only its identity is needed
// here.
constexpr int kCapabilityStatePlay = 17;
// The text window hidden away by the bar's hide button: the artwork is all
// that is left on screen, the hide button itself goes enabled = 0, and a click
// brings the window back instead of advancing. Only one action can apply.
constexpr int kCapabilityStateTextHidden = 8;
// 9 was a second title state, for a title with nothing to continue. Three of
// its entries turned out to be conditional, not one, so they are flags on the
// one title state instead.
// Any screen that is not the title and not play. Which actions apply is
// decided by the controls the screen actually carries rather than by a list of
// state names: the backlog has a "back" control but no "title" one, and states
// nobody has visited yet (cgmode, scenemode, soundmode, search) would
// otherwise fall through every branch and leave the previous set registered.
constexpr int kCapabilityStateMenuBackOnly = 10;
// A recognised screen carrying none of the controls we drive. Registering
// nothing is the honest answer; the alternative was stale actions.
constexpr int kCapabilityStateBare = 11;
// The load screen. It carries the same back/title controls as the other menu
// screens, but also the save slots, and entering it is the moment to say what
// is in them -- the slot numbers mean nothing on their own.
constexpr int kCapabilityStateLoad = 12;
// The save screen. Same list as load, different mode: occupied slots are
// writable there rather than loadable, so what is worth saying on entry is
// which slots are free.
constexpr int kCapabilityStateSave = 13;
// The voice tab: the same list again, holding recorded lines instead of saves.
// Pressing one replays it, the way the backlog replays a line.
constexpr int kCapabilityStateVoice = 14;
// The backlog. What it offers lives in ScreenBacklog; only its identity is
// needed here.
constexpr int kCapabilityStateBacklog = 15;
// The Extra screen. What it offers lives in ScreenGallery; only its identity
// is needed here.
constexpr int kCapabilityStateGallery = 16;
// The language screen the game opens once, on the very first launch. It reports
// itself as "option" like the settings screen and carries the same "back"
// control, but that control is the OK of a first-run prompt, not a way back to
// a screen that does not exist yet.
constexpr int kCapabilityStateLanguageSelect = 18;

// The per-slot edit menu on a save screen. A state of its own rather than a
// flag on the slot screens: it takes the screen the way a dialog does, so it
// carries its own set and its choice is forced.
constexpr int kCapabilityStateEditMenu = 19;

bool ClaimActionId(std::string const &id) {
	std::lock_guard<std::mutex> lock(g_ActionIdsMutex);
	if (!g_ActionIdSet.insert(id).second) {
		return false;
	}
	g_ActionIds.push_back(id);
	if (g_ActionIds.size() > kMaxRememberedActionIds) {
		g_ActionIdSet.erase(g_ActionIds.front());
		g_ActionIds.pop_front();
	}
	return true;
}

// Reads a window of the conversation history. Registered only while the
// backlog is open: the history is readable at any time, but advertising it
// everywhere would put an action in front of Neuro on every screen for
// something she asked for by opening the log.

void HandleNeuroAction(std::string const &id,
                       std::string const &name,
                       std::string const &data) {
	if (id.empty()) {
		Log("[Action] Ignoring action without an ID\n");
		return;
	}
	if (!ClaimActionId(id)) {
		Log("[Action] Ignoring duplicate action ID\n");
		return;
	}
	// Noted, not refused. A name that was never offered still reaches its
	// handler, which answers for it the way it answers for anything else --
	// that is deliberate, and it is how the quick menu's buttons stay reachable
	// while the bar is retracted. What we did not have is any idea of how often
	// this happens and to which actions, and a line in the log is the cheapest
	// way to find out before deciding whether it should be refused at all.
	if (!NeuroActionIsRegistered(name.c_str())) {
		Log(("[Action] Unoffered: " + name + "\n").c_str());
	}
	// Read before the handler runs: it may change the screen, and its answer
	// settles the modal it was given to, not whatever comes after.
	unsigned int const episode = g_ScreenEpisode.load(std::memory_order_acquire);
	bool const answersModal =
	    (name == "answer_dialog" || name == "close_edit_menu" ||
	     name == "edit_comment" || name == "edit_copy" || name == "edit_move" ||
	     name == "edit_erase" || name == "confirm_language") &&
	    NeuroActionIsRegistered(name.c_str());
	bool const mayOpenModal = ActionMayOpenModal(name);
	// Cleared before the handler runs so a handler that answers nothing at all
	// cannot be read as a success left over from the previous action.
	g_LastActionResultSucceeded.store(false, std::memory_order_release);

	// Handlers answer before returning, so the flag covers exactly the window
	// in which a result is owed. The refresh reads it to hold back a force.
	g_ActionInFlight.store(true, std::memory_order_release);
	struct InFlightGuard {
		bool answersModal;
		bool mayOpenModal;
		unsigned int episode;
		~InFlightGuard() {
			bool const ok =
			    g_LastActionResultSucceeded.load(std::memory_order_acquire);
			// A failed answer leaves the modal wanting its force. Settled before
			// the flag clears, so the refresh cannot slip one in between.
			if (answersModal && ok) {
				g_ForcedEpisode.store(episode, std::memory_order_release);
			}
			if (mayOpenModal && ok) {
				g_NeuroModalUntilMs.store(GetTickCount64() + kNeuroModalWindowMs,
				                          std::memory_order_release);
			}
			g_ActionInFlight.store(false, std::memory_order_release);
		}
	} guard{answersModal, mayOpenModal, episode};

	if (name == "go_back" || name == "return_to_title" ||
	    name == "jump_to_line" || name == "save_backlog_voice") {
		ScreenBacklog::ForgetScroll();
	}

	// Every action belongs to the screen that offers it, and each module answers
	// for its own names. An action nobody claims is answered here rather than
	// left silent: the specification asks for a failing result on an unknown
	// name, and silence would leave Neuro waiting.
	if (ScreenPlay::AnswerWhileCovered(id, name) ||
	    ScreenTitle::Handle(id, name, data) ||
	    ScreenPlay::Handle(id, name, data) ||
	    ScreenMenu::Handle(id, name, data) ||
	    ScreenSlots::Handle(id, name, data) ||
	    ScreenBacklog::Handle(id, name, data) ||
	    ScreenGallery::Handle(id, name, data) ||
	    ScreenNotebook::Handle(id, name, data)) {
		return;
	}
	// Named, because a refusal reaches her alongside whatever else she has
	// asked for, and one that does not say which action it answers cannot be
	// lined up with any of them.
	NeuroSendActionResult(
	    id.c_str(), false,
	    ("There is no action called " + name +
	     ". On the settings screen, read_shortcuts lists the quick menu's "
	     "actions.")
	        .c_str());
}

int SyncedCapabilityKind() {
	long long const key = g_SyncedCapabilityState.load(std::memory_order_acquire);
	return key < 0 ? kCapabilityStateUnknown
	               : static_cast<int>((key >> 32) & kCapabilityKindMask);
}

// Names the screen for the context feed. Neuro is otherwise navigating blind:
// the action set changes, but nothing says what is now in front of her.
char const *ScreenName(int kind) {
	switch (kind) {
		case kCapabilityStateTitle:
			return "the title screen";
		case kCapabilityStatePlay:
			return "the story";
		case kCapabilityStateLoad:
			return "the load screen";
		case kCapabilityStateSave:
			return "the save screen";
		case kCapabilityStateBacklog:
			return "the backlog";
		case kCapabilityStateGallery:
			return "the Extra screen";
		case kCapabilityStateVoice:
			return "the voice collection";
		case kCapabilityStateMenu:
			return "a settings screen";
		case kCapabilityStateMenuBackOnly:
			return "a menu screen";
		case kCapabilityStateDialog:
			return "a confirmation dialog";
		// Named but not announced through this path: the branch that registers
		// it sends its own line, which has to say what the screen wants rather
		// than only where we are.
		case kCapabilityStateLanguageSelect:
		case kCapabilityStateEditMenu:
			return nullptr;
		case kCapabilityStateTextHidden:
			return "the story with the interface hidden";
		default:
			return nullptr;
	}
}

void SyncCapabilities(int kind, int payload = 0) {
	long long key = CapabilityKey(kind, payload);
	if (kind == kCapabilityStatePlay) {
		ScreenNotebook::FollowStory();
		key |= static_cast<long long>(ScreenNotebook::StateKey())
		       << kNotebookKeyShift;
	}
	if (kind == kCapabilityStateVoice && ProbeVoiceSaveMode("voice mode key")) {
		key |= 1LL << kVoiceKeepingKeyShift;
	}
	int const previousKind = SyncedCapabilityKind();
	int const announcedKind = g_AnnouncedKind.load(std::memory_order_acquire);
	if (key == g_SyncedCapabilityState.load(std::memory_order_acquire)) {
		return;
	}
	// A screen that is genuinely being left forgets what it said, so arriving
	// somewhere again describes it again. A session starting over is not that:
	// there the previous kind is Unknown because we forgot it, while Neuro still
	// remembers every word -- and repeating it all is exactly what we are trying
	// not to do.
	if (previousKind != kind && previousKind != kCapabilityStateUnknown) {
		ForgetScreenAnnouncement();
	}
	if (kind == kCapabilityStateTitle || kind == kCapabilityStateTitleLoading) {
		ScreenNotebook::Close();
		ResetFlatVoiceState();
	}
	// A question about a load or a jump may be answered by the player's own
	// click, which no action of ours sees: the notebook is told when one comes
	// up and when it goes.
	if (kind == kCapabilityStateDialog) {
		ScreenNotebook::NoteJumpAsked(ScreenMenu::DialogAsksForJump());
	} else if (previousKind == kCapabilityStateDialog) {
		ScreenNotebook::NoteJumpDialogClosed();
	}
	// A slot list waiting to be announced describes a screen that is gone once
	// we are somewhere else. The edit menu is not somewhere else -- it stands
	// over the same screen and returns to it.
	if (kind != kCapabilityStateLoad && kind != kCapabilityStateSave &&
	    kind != kCapabilityStateVoice && kind != kCapabilityStateEditMenu) {
		ScreenSlots::ForgetPendingContext();
	}
	if (kind != kCapabilityStateGallery) {
		ScreenGallery::ForgetMusicWindow();
	}
	if (kind != kCapabilityStateBacklog) {
		ScreenBacklog::ForgetScroll();
	}
	if (kind == kCapabilityStateTitleLoading) {
		// No action can succeed yet, so advertise none. The explanatory context
		// is not sent here: this state is entered during plugin init, before the
		// SDK connects, and NeuroSendContext drops anything sent while not ready.
		// RefreshPrototypeActionState retries it until it lands.
		NeuroSetRegisteredActions(nullptr, 0);
		Log("[Action] Capabilities: title-loading (none)\n");
	} else if (kind == kCapabilityStateTitle) {
		ActionSet set;
		ScreenTitle::AppendActions(set, payload);
		NeuroSetRegisteredActions(set.data(), set.count());
		ScreenTitle::SendEnteringContext(payload);
		Log(("[Action] Capabilities: title (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStatePlay) {
		ActionSet set;
		ScreenPlay::AppendActions(set, payload);
		ScreenNotebook::AppendActions(set, ScreenPlay::HasPanel(payload));
		NeuroSetRegisteredActions(set.data(), set.count());
		std::string summary = "[Action] Capabilities: ";
		summary += ScreenPlay::HasChoice(payload) ? "choice" : "game";
		if (ScreenPlay::HasPanel(payload)) {
			summary += "+panel";
		}
		Log((summary + " (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateTextHidden) {
		ActionSet set;
		ScreenPlay::AppendHiddenActions(set);
		NeuroSetRegisteredActions(set.data(), set.count());
		Log(("[Action] Capabilities: ui-hidden (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateDialog) {
		ActionSet set;
		ScreenMenu::AppendDialogActions(set);
		NeuroSetRegisteredActions(set.data(), set.count());
		// A confirmation is modal: the game stands still and offers nothing
		// else on screen, so the answer is forced rather than merely offered.
		// The force itself is left to the refresh, which waits until no action
		// result is owed.
		Log(("[Action] Capabilities: dialog (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateEditMenu) {
		ActionSet set;
		ScreenSlots::AppendEditMenuActions(set, payload);
		NeuroSetRegisteredActions(set.data(), set.count());
		ScreenSlots::SendEditMenuContext(payload);
		// Like the dialog: the force itself is left to the refresh, which waits
		// until no action result is owed. The menu is usually opened by an
		// action of Neuro's own, so one always is at this moment.
		Log(("[Action] Capabilities: edit menu (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateMenu ||
	           kind == kCapabilityStateMenuBackOnly) {
		// The settings screen carries tabs and a way back to the title; the
		// other menu screens carry neither, and their tab count is zero.
		ActionSet set;
		ScreenMenu::AppendMenuActions(set, payload, kind == kCapabilityStateMenu);
		NeuroSetRegisteredActions(set.data(), set.count());
		Log(("[Action] Capabilities: menu (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateLoad) {
		ActionSet set;
		ScreenSlots::AppendActions(set, ScreenSlots::Mode::Load, payload);
		NeuroSetRegisteredActions(set.data(), set.count());
		ScreenSlots::QueueEnteringContext(ScreenSlots::Mode::Load, payload);
		Log(("[Action] Capabilities: load (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateSave) {
		ActionSet set;
		ScreenSlots::AppendActions(set, ScreenSlots::Mode::Save, payload);
		NeuroSetRegisteredActions(set.data(), set.count());
		ScreenSlots::QueueEnteringContext(ScreenSlots::Mode::Save, payload);
		Log(("[Action] Capabilities: save (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateGallery) {
		// Only on the way in. The payload changes whenever a picture opens or a
		// page turns, and repeating the whole track list at each of those would
		// bury everything else.
		if (announcedKind != kCapabilityStateGallery) {
			ScreenGallery::SendEnteringContext();
		}
		ActionSet set;
		ScreenGallery::AppendActions(set, payload);
		NeuroSetRegisteredActions(set.data(), set.count());
		Log(("[Action] Capabilities: extra (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateBacklog) {
		// Only on the way in, not on every scroll: the flags change constantly
		// while paging, and the size of the history does not.
		if (announcedKind != kCapabilityStateBacklog) {
			ScreenBacklog::SendEnteringContext();
		}
		ActionSet set;
		ScreenBacklog::AppendActions(set, payload);
		NeuroSetRegisteredActions(set.data(), set.count());
		Log(("[Action] Capabilities: backlog (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateVoice) {
		ActionSet set;
		ScreenSlots::AppendActions(set, ScreenSlots::Mode::Voice, payload);
		NeuroSetRegisteredActions(set.data(), set.count());
		ScreenSlots::QueueEnteringContext(ScreenSlots::Mode::Voice, payload);
		Log(("[Action] Capabilities: voice (" + set.names() + ")\n").c_str());
	} else if (kind == kCapabilityStateLanguageSelect) {
		ActionSet set;
		ScreenMenu::AppendLanguageActions(set);
		NeuroSetRegisteredActions(set.data(), set.count());
		// The notice goes through the retry in the refresh rather than being
		// sent here: this screen is up while the SDK may still be connecting.
		Log(("[Action] Capabilities: language-select (" + set.names() + ")\n")
		        .c_str());
	} else if (kind == kCapabilityStateBare) {
		NeuroSetRegisteredActions(nullptr, 0);
		Log("[Action] Capabilities: bare (none)\n");
	}
	// Only when the screen itself changed, not when its actions merely shifted:
	// the quick menu sliding in and out must not narrate itself.
	if (announcedKind != kind) {
		char const *const name = ScreenName(kind);
		if (name) {
			NeuroSendContext((std::string("Now on ") + name + ".").c_str(), true);
		}
	}
	// Only once it can have reached her: a screen entered while the link is down
	// was told to nobody.
	if (NeuroIsReady()) {
		g_AnnouncedKind.store(kind, std::memory_order_release);
	}
	// After the registration: an action arriving in between is then counted
	// against the screen being left. Back-to-back dialogs share the same kind
	// but carry a different text-part hash, so each dialog gets its own episode.
	if (previousKind != kind || kind == kCapabilityStateDialog) {
		g_ScreenEpisode.fetch_add(1, std::memory_order_acq_rel);
		g_EpisodeEnteredMs.store(GetTickCount64(), std::memory_order_release);
	}
	g_SyncedCapabilityState.store(key, std::memory_order_release);
}

}  // namespace

void RebuildActionSet() {
	g_SyncedCapabilityState.store(kCapabilityStateUnknown,
	                              std::memory_order_release);
}

void NoteFirstRunDetected() {
	g_FirstRunHintPending.store(true, std::memory_order_release);
}

// Everything we hold that belongs to one server rather than to the game.
//
// A reconnect brings a server that never saw any of it: not the set we sent,
// not the force we asked for, not the ids it handed out.
//
// Clearing the synced capability state is what makes the next refresh treat the
// screen as new, re-register the set and force whatever modal is up.
void ForgetSession() {
	g_SyncedCapabilityState.store(kCapabilityStateUnknown,
	                              std::memory_order_release);
	// The two notices are deliberately not reset here. What she was told
	// survives a disconnect -- "Context survives disconnects: what you told her
	// before is still known to her when you come back" -- so re-sending them on
	// every reconnect would say the same thing twice. A force is the opposite:
	// the new server never saw it, so it has to go again.
	g_ActionInFlight.store(false, std::memory_order_release);
	g_NeuroModalUntilMs.store(0, std::memory_order_release);
	std::lock_guard<std::mutex> lock(g_ActionIdsMutex);
	g_ActionIds.clear();
	g_ActionIdSet.clear();
}

void InitializePrototypeActionRouter() {
	NeuroSetActionHandler(HandleNeuroAction);
	NeuroSetSessionHandler(ForgetSession);
	// Init runs during the startup splashes, so nothing is dispatchable yet;
	// the monitor promotes this to the real title state once the menu is usable.
	SyncCapabilities(kCapabilityStateTitleLoading);
}

void ShutdownPrototypeActionRouter() {
	NeuroSetActionHandler(nullptr);
	NeuroSetSessionHandler(nullptr);
	ForgetSession();
	// Unloading is not a reconnect: nothing of ours survives it, notices
	// included, and the next load starts a game that has said nothing yet.
	g_TitleLoadingNoticeSent.store(false, std::memory_order_release);
	g_AnnouncedKind.store(kCapabilityStateUnknown, std::memory_order_release);
	ScreenMenu::ResetLanguageNotice();
}

// Retried every poll until accepted: the loading state starts before the SDK
// connects, and NeuroSendContext drops anything sent while not ready rather
// than queueing it, so a single send on entering the state would be lost.
void TrySendTitleLoadingNotice() {
	if (g_TitleLoadingNoticeSent.load(std::memory_order_acquire)) {
		return;
	}
	if (NeuroSendContext(
	        "The game is starting up. The main menu is not available yet.",
	        true)) {
		g_TitleLoadingNoticeSent.store(true, std::memory_order_release);
	}
}

void TrySendFirstRunHint() {
	if (!g_FirstRunHintPending.load(std::memory_order_acquire)) {
		return;
	}
	if (NeuroSendContext(
	        "Tip: on the settings screen (open_settings), read_shortcuts lists "
	        "the quick menu's actions, and set_song_lyrics lets you turn timed "
	        "song lyrics on or off or change their language (en, jp, both).",
	        true)) {
		g_FirstRunHintPending.store(false, std::memory_order_release);
	}
}

// Defined below, beside the force machinery it uses; called from the screen
// resolver that follows.
void ForceLanguageOnceNoticed();

// Resolves any screen that is not the title, play, or one the refresh knows
// by name. Also the fallback when a known screen cannot be read: leaving the
// previous set registered would advertise actions from another screen.
void SyncScreenByControls(bool stateChanged) {
	// Anything that is neither the title nor play. Rather than matching a
	// list of screen names -- which kept missing ones, and left the previous
	// actions registered when it did -- ask the screen which controls it
	// carries. The backlog has "back" but no "title"; option/load/save carry
	// both; cgmode, scenemode, soundmode, voicemode and search have not been
	// visited yet and resolve themselves the same way.
	//
	// Re-probed only when the state string changes, so sitting on a screen
	// costs nothing beyond the one snapshot.
	int const synced = SyncedCapabilityKind();
	bool const settled =
	    synced == kCapabilityStateMenu || synced == kCapabilityStateMenuBackOnly;
	// Re-read every poll, not once on the way in: the seventh settings tab is
	// not there yet when the screen is entered, so a single early sample fixes
	// the maximum at six for as long as it stays open. The button probes below
	// stay behind the settled check; only this one is cheap enough to repeat.
	if (synced == kCapabilityStateLanguageSelect && !stateChanged) {
		// Sitting on the first-run screen. Nothing about it can change without
		// leaving it, and leaving changes the state string, so the only work
		// left here is landing the notice if the SDK was not ready for it yet.
		ForceLanguageOnceNoticed();
		return;
	}
	if (settled && !stateChanged) {
		SyncCapabilities(synced, ProbeTabCount());
		return;
	} else if (ProbeLanguageScreen("screen language controls")) {
		// Checked before the back/title pair, which cannot tell this screen
		// apart from the backlog: both carry "back" and neither carries
		// "title".
		SyncCapabilities(kCapabilityStateLanguageSelect);
		ForceLanguageOnceNoticed();
	} else if (!ProbeScreenButtonReady("back", "screen back button")) {
		SyncCapabilities(kCapabilityStateBare);
	} else if (ProbeScreenButtonReady("title", "screen title button")) {
		SyncCapabilities(kCapabilityStateMenu, ProbeTabCount());
	} else {
		SyncCapabilities(kCapabilityStateMenuBackOnly, ProbeTabCount());
	}
}

// Called on every poll while a modal stands, and sends its force once. What
// raises a modal -- a confirmation, or the per-slot edit menu -- is usually an
// action of Neuro's own, and the server refuses a force while that action's
// result is still owed, so the first calls may have to wait.
template <typename Send>
void ForceModalOnce(char const *what, Send send, bool immediate = false) {
	if (!NeuroIsReady()) {
		return;
	}
	// Asked first: an action that has just finished has settled its modal by the
	// time the flag reads clear.
	if (g_ActionInFlight.load(std::memory_order_acquire)) {
		return;
	}
	unsigned int const episode = g_ScreenEpisode.load(std::memory_order_acquire);
	if (g_ForcedEpisode.load(std::memory_order_acquire) == episode) {
		return;
	}
	ULONGLONG const now = GetTickCount64();
	bool const byNeuro =
	    immediate || now <= g_NeuroModalUntilMs.load(std::memory_order_acquire);
	if (!byNeuro) {
		ULONGLONG const entered =
		    g_EpisodeEnteredMs.load(std::memory_order_acquire);
		if (entered != 0 && now - entered < kManualModalForceDelayMs) {
			return;
		}
	}
	g_NeuroModalUntilMs.store(0, std::memory_order_release);
	g_ForcedEpisode.store(episode, std::memory_order_release);
	Log((std::string("[Action] Forced: ") + what + "\n").c_str());
	send();
}

// The first-run language screen, forced through the same path as the other
// modals -- but only once its notice has been accepted. Ordering matters: the
// screen is up while the SDK may still be connecting, and a force sent then is
// dropped while the notice is the thing that retries.
void ForceLanguageOnceNoticed() {
	if (!ScreenMenu::TrySendLanguageNotice()) {
		return;
	}
	ForceModalOnce(
	    "language", []() { ScreenMenu::ForceLanguageConfirm(); }, true);
}

void RefreshPrototypeActionState() {
	// One probe per poll: this runs at 5 Hz against the game main thread, so
	// extra round trips here would be pure contention for no new information.
	ScreenSnapshot screen;
	if (!ProbeScreen(screen)) {
		return;
	}
	// Off the story screen no text is going to finish appearing.
	if (screen.state != "game") {
		NeuroReleaseSpeechEnd();
	}

	// Both of these wait for a list to stop moving, so they are driven from
	// here rather than from the capability sync: that runs only when something
	// changed, and waiting is the opposite. The music one also has to notice
	// scrolling that changes nothing else, which is why it polls.
	ScreenSlots::SendPendingContext();
	if (SyncedCapabilityKind() == kCapabilityStateGallery) {
		ScreenGallery::PollMusicWindow();
	}
	if (SyncedCapabilityKind() == kCapabilityStateBacklog) {
		ScreenBacklog::PollScroll();
	}

	// A modal dialog owns the screen: answering it is the only thing that can
	// succeed, and leaving the other actions registered would invite calls that
	// are certain to fail. Checked before the state branches for that reason.
	ScreenSlots::Mode mode = ScreenSlots::Mode::Load;
	bool slotMode = ScreenSlots::ModeForScenario(screen.storage, mode);
	// The per-slot edit menu runs its own scenario, so while it is up the
	// storage names custom.ks and the screen underneath stops being
	// recognisable. The mode it was entered with is what still applies.
	static ScreenSlots::Mode lastSlotMode = ScreenSlots::Mode::Load;
	static bool lastSlotModeKnown = false;
	if (slotMode) {
		lastSlotMode = mode;
		lastSlotModeKnown = true;
	} else if (screen.editMenuReady && lastSlotModeKnown) {
		mode = lastSlotMode;
		slotMode = true;
	} else if (screen.panelShowing && lastSlotModeKnown) {
		// The panel is up but has not finished building. Rebuilding the set from
		// this reading describes neither the screen nor the menu -- it briefly
		// announced a settings screen -- so the previous set is held instead.
		return;
	}

	if (screen.dialogVisible) {
		int payload = 0;
		std::string dialogPart;
		if (ProbeDialogTextPart(dialogPart)) {
			unsigned int h = 2166136261u;
			for (unsigned char c : dialogPart) {
				h = (h ^ c) * 16777619u;
			}
			payload = static_cast<int>(h & 0x7fffffffu);
		}
		SyncCapabilities(kCapabilityStateDialog, payload);
		ForceModalOnce("dialog", []() { ScreenMenu::ForceDialogAnswer(); });
		return;
	}

	// Every distinct state value is logged once, so a screen no branch here
	// recognises leaves a trace instead of looking like "nothing changed".
	static std::string lastObservedState;
	bool const stateChanged = screen.state != lastObservedState;
	if (stateChanged) {
		lastObservedState = screen.state;
		Log(("[Action] Observed state: '" + screen.state + "'\n").c_str());
		// A press waiting in the engine's queue belongs to the screen it was
		// asked for. Once that screen is gone the press may never run, and its
		// flag would go on refusing the next one until it lapsed.
		ClearPendingPresses();
	}

	if (screen.state != "title") {
		TitleOverlay::NoteScreen(screen.state, false);
	}
	if (screen.state == "title") {
		bool ready = false;
		int const title = ScreenTitle::ReadPayload(screen, ready);
		TitleOverlay::NoteScreen(screen.state, ready);
		if (ready) {
			SyncCapabilities(kCapabilityStateTitle, title);
			TrySendFirstRunHint();
		} else if (SyncedCapabilityKind() != kCapabilityStateTitle) {
			// Only before the title has resolved. Once it has, a stray
			// not-ready reading holds the set rather than revoking it.
			SyncCapabilities(kCapabilityStateTitleLoading);
			TrySendTitleLoadingNotice();
		}
	} else if (screen.state.empty()) {
		// Still in the startup splashes: SystemHook.currentState is genuinely an
		// empty string until the title exists. This is the bulk of the wait, so
		// the notice has to cover it -- restricting it to the brief
		// title-but-not-ready window puts it on screen just as the menu appears,
		// where it reads as nonsense.
		//
		// Only believe an empty reading before any real state has been seen.
		// currentState is not a stable field -- it holds unrelated values
		// mid-session, such as "bgmPlaying" over the option screen -- so a stray
		// empty reading treated as "back to loading" would revoke the live action
		// set for no reason.
		int const synced = SyncedCapabilityKind();
		if (synced == kCapabilityStateUnknown ||
		    synced == kCapabilityStateTitleLoading) {
			SyncCapabilities(kCapabilityStateTitleLoading);
			TrySendTitleLoadingNotice();
		}
	} else if (screen.state == "game") {
		// Nothing else can succeed while the window is away: the bar goes with
		// it, and a click restores the window instead of advancing.
		if (ScreenPlay::IsTextHidden(screen)) {
			SyncCapabilities(kCapabilityStateTextHidden);
		} else {
			SyncCapabilities(kCapabilityStatePlay, ScreenPlay::ReadPayload(screen));
		}
		TrySendFirstRunHint();
	} else if (slotMode) {
		// The slot screens go by the scenario they run, not by the state string:
		// the tabs move between the scenarios while the state keeps naming the
		// first one entered.
		int payload = 0;
		if (!ScreenSlots::ReadPayload(screen, payload)) {
			return;
		}
		if (ScreenSlots::PayloadHasEditMenu(payload)) {
			SyncCapabilities(kCapabilityStateEditMenu, payload);
			ForceModalOnce("edit menu", [payload]() {
				ScreenSlots::ForceEditMenuChoice(payload);
			});
		} else {
			SyncCapabilities(mode == ScreenSlots::Mode::Load ? kCapabilityStateLoad
			                 : mode == ScreenSlots::Mode::Save
			                     ? kCapabilityStateSave
			                     : kCapabilityStateVoice,
			                 payload);
		}
	} else if (screen.state == "load" || screen.state == "save" ||
	           screen.state == "voice") {
		// These screens run their own scenarios, so one of their states on
		// another is the screen on its way out, as while a save is loading.
		SyncCapabilities(kCapabilityStateBare);
	} else if (screen.state == "cgmode") {
		int payload = 0;
		// A video from the grid takes a moment to put the player's screen
		// together, and read meanwhile it looks like a settings screen. The
		// set is held until it can be read.
		static bool videoTold = false;
		if (!screen.moviePlaying) {
			videoTold = false;
		} else if (!videoTold) {
			videoTold = true;
			NeuroSendContext("A video is playing. close_cg ends it.", false);
		}
		if (ScreenGallery::ReadPayload(payload)) {
			SyncCapabilities(kCapabilityStateGallery, payload);
		} else if (SyncedCapabilityKind() != kCapabilityStateGallery) {
			SyncCapabilities(kCapabilityStateBare);
		}
	} else if (screen.state == "backlog") {
		int payload = 0;
		if (ScreenBacklog::ReadPayload(payload)) {
			SyncCapabilities(kCapabilityStateBacklog, payload);
		} else {
			SyncCapabilities(kCapabilityStateBare);
		}
	} else {
		SyncScreenByControls(stateChanged);
	}

	ScreenTitle::NoteRefresh(screen.state == "title");
}
