#pragma once

void InitializePrototypeActionRouter();
void ShutdownPrototypeActionRouter();
void RefreshPrototypeActionState();

// Registers the current screen's actions again, after a setting that shapes
// them has changed.
void RebuildActionSet();
