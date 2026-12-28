#pragma once

#include <string>

// TJS probes and dispatches for the action layer. Each returns true only when
// the call succeeded and its condition holds; `tag` identifies the caller in
// debug logs.

bool ProbeStateIs(char const *expected, char const *tag);
// Checks the active conductor's scenario (follows save/load/voice tab
// switches).
bool ProbeScenarioIs(char const *expected, char const *tag);
// True on screens sharing the plain "back" control (option, load, save, voice,
// backlog).
bool ProbeStateIsMenuScreen(char const *tag);
bool ProbeStateIsSettingsScreen(char const *tag);

// Single round-trip snapshot for the 5 Hz capability refresh.
struct ScreenSnapshot {
	std::string state;
	std::string storage;
	bool dialogVisible = false;
	bool choiceVisible = false;
	bool quickMenuOut = false;
	bool quickMenuVisible = false;
	bool textWindowHidden = false;
	bool autoMode = false;
	bool skipMode = false;
	bool titleReady = false;
	bool titleShowsContinue = false;
	bool titleCanContinue = false;
	bool titleShowsExtra = false;
	bool titleCanOpenExtra = false;
	bool titleShowsTrueEnd = false;
	bool titleOverlay = false;
	bool panelShowing = false;
	bool editMenuReady = false;
	bool moviePlaying = false;
	bool movieSkippable = false;
};
bool ProbeScreen(ScreenSnapshot &out);

// Controls in kag.current.names[...].
bool ProbeScreenButtonReady(char const *button, char const *tag);
bool DispatchScreenButton(char const *button,
                          char const *tag,
                          bool hover = true);
bool DispatchScreenButtonHover(char const *button, bool on, char const *tag);
bool ProbeScreenButtonHovered(char const *button, char const *tag);
// First-launch language confirmation screen (reports state "option" with
// lang_text and no "title").
bool ProbeLanguageScreen(char const *tag);

bool ProbeCanContinue(char const *tag);
bool ProbeClickWaiting(char const *tag);
bool DispatchPrimaryClick(char const *tag);

// Single-round-trip dialogue advance (checks state, movie, wait, and clicks).
enum class AdvanceResult {
	Unavailable,
	Advanced,
	NotInStory,
	MoviePlaying,
	NothingWaiting,
	StillRunning,
};
AdvanceResult AdvanceDialogue(char const *tag);

void ClearPendingPresses();
bool LastPressWasBusy();
bool DispatchMovieSkip(char const *tag);

// Choice layer; `index` is 0-based.
bool ProbeChoiceLayerReady(char const *tag);
bool ProbeChoiceButtonReady(int index, char const *tag);
bool ProbeChoiceButtonGreyed(int index, char const *tag);
bool DispatchChoice(int index, char const *tag);
bool ProbeChoiceOptions(std::string &out);

// Quick menu bar (driven via updown and _dropdown).
bool ProbeQuickMenuCanDropDown(char const *tag);
bool ProbeQuickMenuCameOut(char const *tag);
bool ProbeQuickMenuHasUpdown(char const *tag);
bool DispatchQuickMenuOpen(char const *tag);
bool DispatchQuickMenuClose(char const *tag);
bool ProbeQuickMenuButtonReady(char const *button, char const *tag);
bool DispatchQuickMenuButton(char const *button, char const *tag);
bool ProbeQuickMenuGreyedByAuto(char const *button, char const *tag);
bool ProbeQuickMenuGreyedBySkip(char const *button, char const *tag);
bool ProbeAutoRunning(char const *tag);
bool ProbeSkipRunning(char const *tag);
bool ProbeTextWindowHidden(char const *tag);
bool ProbeMoviePlaying(char const *tag);
bool DispatchShowTextWindow(char const *tag);

// Save / load / voice slot screens. Bookmark indices are 0-based; UI slot
// numbers are 1-based.
bool ProbeBookmarkExists(int number, char const *tag);
bool ProbeLoadAccepted(char const *tag);
bool ProbeSaveWindow(int &offset, int &page);
bool ProbeSaveTabs(int &visibleMask, int &enabledMask);
bool ProbeEditButtonReady(int position, char const *tag);
bool DispatchEditButton(int position, char const *tag);
bool ProbeEditMenuItems(int &visibleMask, int &enabledMask, char const *tag);
bool DispatchEditMenuItem(char const *item, char const *tag);
bool DispatchEditMenuItemHover(char const *item, bool on, char const *tag);
bool DispatchCloseEditMenu(char const *tag);
bool ProbeEditMenuSlot(int &position, char const *tag);
bool ProbeCommentWindowOpen(char const *tag);
bool ProbeSlotComment(int position, std::string &out, char const *tag);
bool DispatchSetComment(int position, std::string const &text, char const *tag);
bool ProbeCopyMode(int &mode, char const *tag);
bool ProbeSlotsShowBase(int base, char const *tag);
bool ProbeSlotWindow(bool voice,
                     int &base,
                     int &page,
                     int &fresh,
                     std::string &out);
// "<exists>\t<title>\t<date>\t<comment>\t<last line>".
bool ProbeSlotDetails(int position, std::string &out);
int ProbeSavePageCount();
bool ProbeVoiceExists(int index, char const *tag);
// "<speaker>\t<scene>\t<text>\t<newest>".
bool ProbeVoiceLine(int index, std::string &out);
bool ProbeVoiceSaveMode(char const *tag);

// Backlog screen and history store.
bool ProbeBacklogButtons(int &flags);
struct BacklogLineButtons {
	int jumpMask = 0;
	int voiceMask = 0;
	int saveMask = 0;
};
bool ProbeBacklogLineButtons(BacklogLineButtons &buttons);
bool ProbeHistoryCount(int &total);
// `langType`: 0 = Japanese, -1 = current display language.
bool ProbeHistoryWindow(int from, int count, int langType, std::string &out);
bool ProbeSceneWindow(int from, int count, int langType, std::string &out);
bool ProbeBacklogWindowRange(int &first, int &count);
bool ProbeBacklogBlockCount(int &count);
// "<speaker>\t<line>" for the line currently on screen.
bool ProbeCurrentLine(int langType, std::string &out);
// Reads history directly without opening the backlog GUI. `from <= 0` takes the
// last `count` lines; `from >= 1` starts at that 1-based line number.
bool ProbeRecentHistory(int from, int count, std::string &out);
bool DispatchBacklogLineButton(char const *verb, int index, char const *tag);

// Extra screen (CG gallery + music player).
struct GalleryState {
	int page = 0;
	int pageCount = 0;
	int squareCount = 0;
	int trackCount = 0;
	int trackOffset = 0;
	int scrollMask = 0;
	int variantsLeft = 0;
	bool viewOpen = false;
};
bool ProbeGallery(GalleryState &state);

struct CgScrollState {
	int canScroll = 0;
	int left = 0;
	int maxLeft = 0;
	int top = 0;
	int maxTop = 0;
};
bool ProbeCgScroll(CgScrollState &state, char const *tag);
bool DispatchCgScroll(int horizontal, int vertical, char const *tag);
bool ProbeMusicVolume(int &volume, char const *tag);
// Updates stored setting, playback volume, and slider knob together.
bool DispatchMusicVolume(int volume, char const *tag);
bool ProbeMusicScroll(int &position, int &limit, char const *tag);
bool DispatchMusicScroll(int position, char const *tag);
bool ProbeMusicList(std::string &rows, char const *tag);
bool ProbeMusicPlaying(std::string &storage,
                       std::string &title,
                       char const *tag);
bool DispatchGalleryItem(char const *verb, int index, char const *tag);
bool DispatchGalleryNextView(char const *tag);
// Uses right-click (*view_rclick -> *view_quit); controller onNext crashes
// after a video finishes.
bool DispatchGalleryExit(char const *tag);
bool HoverGalleryItem(char const *prefix, int index, char const *tag);

// Uses SystemAction.exit() to raise AskExit rather than a bare kag.close().
bool DispatchExitRequest(char const *tag);

int ProbeTabCount();
bool ProbeDialogVisible(char const *tag);
bool ProbeAsksBefore(char const *setting, char const *tag);
// Valid only while a dialog is open (retains the last value after closing).
bool ProbeDialogTextPart(std::string &part);
bool ProbeLoadSelectionTitle(std::string &title);
bool ProbeQuickLoadTitle(std::string &title);
bool ProbeDialogLinkReady(bool confirm, char const *tag);
bool DispatchDialogLink(bool confirm, char const *tag);

bool ProbeCurrentMusic(std::string &bgm,
                       bool &playing,
                       std::string &movie,
                       char const *tag);
