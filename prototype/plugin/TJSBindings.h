#pragma once

#include <string>

void RegisterTJSBindings();
void UnregisterTJSBindings();
void RetryInstallExitHookIfReady();

// Reads the tables of sound and voice descriptions from neuro-assets beside the
// game.
// Waits on the disk, so not for the game's main thread.
void LoadAssetTables();

// Description of a live music state from the loaded audio table (without a
// trailing period), or empty when silent, disabled, or not spoken of.
std::string DescribeMusicTrack(std::string const &bgm,
                               bool playing,
                               std::string const &movie);

// Requests clearing any active emotionless-voice run on the main thread
// (e.g. when returning to the title screen).
void ResetFlatVoiceState();
