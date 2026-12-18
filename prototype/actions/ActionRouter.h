#pragma once

void InitializePrototypeActionRouter();
void ShutdownPrototypeActionRouter();
void RefreshPrototypeActionState();

// Registers the current screen's actions again, after a setting that shapes
// them has changed.
void RebuildActionSet();

// Marks that the first-run setup just applied on this launch, so a one-time
// hint about the settings screen's extra actions is sent once Neuro connects.
void NoteFirstRunDetected();
