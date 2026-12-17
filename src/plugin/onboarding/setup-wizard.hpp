#pragma once

class QMainWindow;

namespace pm {
class ChannelManager;
}

namespace pm::onboarding {

// The setup wizard: a few plain-language questions that set up the VJ
// Mixer (through ChannelManager::setUp, the same code as the dock's
// "Set up..." button), the dock layout, the beat clock's audio source and
// tempo input, a clip folder and an optional demo set.
//
// Opens the wizard (Tools > Projection Mapping Setup Wizard). One window at
// a time: a second call raises the open one.
void showSetupWizard(ChannelManager *mixer, QMainWindow *mainWindow);

// Once per OBS profile folder (a flag in OBS's user config), shortly after
// OBS has loaded: opens the wizard unless the VJ Mixer is already set up in
// this collection. Used up whether the user finishes or cancels.
void showSetupWizardOnce(ChannelManager *mixer, QMainWindow *mainWindow);

// A scene collection change: the first run's pending check waits until the
// next collection has loaded, since the mixer state is empty in between.
void setupWizardCollectionCleanup();
void setupWizardCollectionChanged();

// OBS is closing: cancels the first run's pending check, closes an open
// wizard without applying it, and keeps the wizard from opening again.
void closeSetupWizard();

} // namespace pm::onboarding
