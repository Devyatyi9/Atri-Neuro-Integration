#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

// Polls `ready` every kScreenPollMs until true or `timeoutMs` elapses.
bool WaitForScreen(std::function<bool()> const &ready, DWORD timeoutMs);

constexpr DWORD kPageChangeSettleMs = 1200;
constexpr DWORD kDialogSettleMs = 150;
constexpr DWORD kHoverPreviewMs = 400;
constexpr DWORD kHoverSoundMs = 250;
constexpr DWORD kScreenPollMs = 40;

constexpr char const *kPressStillRunning =
    "The last press is still going through; try again in a moment.";

// Reports a button press result, distinguishing busy-queue refusals from
// unavailable controls.
void AnswerPress(std::string const &id,
                 bool ok,
                 char const *okMessage,
                 char const *failMessage);

// If auto/skip mode greys out `button`, sends a refusal explaining how to stop
// it and returns true.
bool AnswerGreyedByMode(std::string const &id, char const *button);

void HandleScreenButtonAction(std::string const &id,
                              std::string const &data,
                              char const *action,
                              char const *state,
                              char const *button,
                              char const *okMessage,
                              char const *failMessage);

// Returns 0 for Japanese, -1 for the currently displayed game language.
int ParseReadLanguage(std::string const &data);

// Sends a screen-entry announcement unless identical to the previous one
// (prevents duplicate announcements across reconnects).
bool SendScreenAnnouncement(std::string const &text);
void ForgetScreenAnnouncement();

std::string BoundedIntSchema(char const *field, int maximum);
std::string RangeIntSchema(char const *field, int minimum, int maximum);
std::string EnumStringSchema(char const *field,
                             std::vector<char const *> const &values);
