#pragma once

void InitializeActionRouter();
void ShutdownActionRouter();
void RefreshActionState();

// Re-registers the current screen's actions after a runtime setting changes.
void RebuildActionSet();

// Marks that first-run setup just applied so the settings hint is sent once.
void NoteFirstRunDetected();
