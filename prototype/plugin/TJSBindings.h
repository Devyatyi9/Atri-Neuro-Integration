#pragma once

void RegisterTJSBindings();
void UnregisterTJSBindings();
void RetryInstallExitHookIfReady();

// Reads the tables of sound and voice descriptions from neuro-assets beside the
// game.
// Waits on the disk, so not for the game's main thread.
void LoadAssetTables();
