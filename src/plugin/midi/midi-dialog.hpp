#pragma once

class QWidget;

namespace pm {

class ChannelManager;
class MidiRouter;

// The MIDI settings window: controller profile and ports, strips and banks,
// the mapping table (with learn and obs-midi-mg import), and a live monitor.
// One instance, reused.
void showMidiDialog(MidiRouter *midi, ChannelManager *mixer, QWidget *parent);

} // namespace pm
