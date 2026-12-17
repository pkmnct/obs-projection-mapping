# Tempo reference

[Docs home](../README.md) · [Tempo sync guide](../tempo-sync.md)

The beat clock, its inputs (Ableton Link, MIDI clock, Pro DJ Link, audio), the Beat Modulate filter and the scripting API.


One beat clock runs inside OBS for the whole plugin. It follows your DJ
gear or software when it can, and keeps time on its own when it can't.
Clips, the Beat Modulate filter and quantized snapshot recalls all read it,
and so can other plugins and scripts.

## The Tempo dock

**Docks > Tempo** shows the BPM, the input driving the clock and the beat
in the bar (beat 1 is marked). From there:

- **Tap**: tap the beat. The first tap of a series is beat 1 of the bar.
  While an external input drives the clock, a tap only marks beat 1.
- **Resync**: now is beat 1. **<** and **>** nudge the beat.
- **Follow**: **Auto** follows the first live input, in this order: Pro DJ
  Link, Ableton Link, MIDI clock, audio. Or pick one input. When nothing
  is live, the internal tempo carries on at the last tempo heard.
- **Internal**: the tempo and beats per bar used when no input drives.
- **Launch**: snapshot recalls wait for the next beat or bar, so changes
  land on the beat (Immediately turns it off).
- **Inputs**: each input's status; green drives the clock, amber is live.
  **Settings...** sets them up.

Tap, resync and nudge are hotkeys (**Settings > Hotkeys**, "Tempo: ...")
and MIDI targets (**MIDI... > Mappings**). A tap sent by MIDI is timed
from when the message arrived.

The tempo also shows in OBS's **status bar**, at the bottom of the
window: the beat boxes and the BPM, so it stays visible with the dock
closed. Click it to open the Tempo dock. To hide it, right-click it, or
untick **Show the tempo in OBS's status bar** under **Settings... >
Display**.

Tempo settings are per machine
(`plugin_config/obs-projection-mapping/tempo.json`).

## Beat Modulate filter

Add **Beat Modulate** to any source (camera, image, browser, scene) to
move something on the beat. An LFO sweeps between **Low** and **High**
every chosen length (1/16 beat to 64 beats), shaped as sine, triangle,
saw, square, pulse (a flash that decays) or random. It modulates:

- **Opacity**, **Brightness** or **Zoom in**, in percent, drawn by the
  filter itself, or
- **a setting** of the source or of another filter on it: any number, such
  as a colour correction's hue, a shader parameter or a crop. Low and High
  are then in that setting's own units.

Stack several to combine them. Phase offsets let two filters alternate.

## For other plugins and scripts

The clock is on libobs's global proc and signal handlers:

```
proc   void pm_tempo_get(out float bpm, out float beat, out int quantum,
                         out string source, out bool playing)
proc   void pm_tempo_tap()
proc   void pm_tempo_resync()
proc   void pm_tempo_set_bpm(in float bpm)
proc   void pm_tempo_nudge(in float beats)
signal void pm_tempo_beat(int beat, int beat_in_bar, int bar, float bpm)
signal void pm_tempo_bar(int bar, float bpm)
```

`beat` counts beats on a continuous timeline, and bars start on multiples
of `quantum`. The signals fire on the graphics thread.

## Inputs

### Ableton Link

The tempo clock joins the [Ableton Link](https://www.ableton.com/link/)
session on the local network (on by default; tempo settings). While any
other Link app is in the session (Ableton Live, Traktor, Rekordbox, Serato,
phone apps) the clock follows its tempo and beat exactly, with bars at the
plugin's beats per bar. Alone in the session it reports nothing, so the
clock falls back to the next input or the internal tempo.

- **Start/stop sync** (off by default) follows the session's play state;
  the other apps need it on too.
- **Send tempo changes to the session** (on by default): when the internal
  tempo drives the clock (no peers, or the clock set to Internal), a tempo
  typed, tapped or set here is sent to the session, so the plugin can lead.
  A tempo heard from an input is never sent back.

`link-probe` (built with the plugin; no OBS needed) joins the session and
prints the peers, tempo and beat as the plugin sees them;
`link-probe --tempo 128` is a peer that sets the session to 128 BPM.

### MIDI clock

The tempo clock follows MIDI clock (24 pulses per beat) from one input
port, chosen in the tempo settings: a DJ mixer, CDJ, drum machine or DAW.
The tempo is fitted over the last four beats, so a jittery clock still
reads steady, and a tempo change is followed within a beat. **Start** makes
the next pulse beat 1 of a bar and **song position** sets the position;
**stop** pauses beats, and a clock that keeps running while stopped still
gives the tempo. Without either, beats are counted from the first pulse.

The clock port is opened apart from the mixer's controllers. On macOS,
and on Windows with Windows MIDI Services (Windows 11), one port can serve
both; with plain WinMM a port usually opens only once, so a clock port
can't also be a controller.

### Pro DJ Link

The tempo clock can follow Pioneer CDJ and XDJ players on a Pro DJ Link
network. Turn it on in the tempo settings (it is off by default, because
listening opens UDP ports and the Windows firewall asks about them). Each
beat a player sends sets the tempo (the track's BPM times the pitch) and
the position in the bar. Players send beats only while they play tracks
analysed by rekordbox.

- **Follow**: **Auto** follows the tempo master, else the on-air deck, else
  any playing deck, and stays with a deck while it keeps its place in that
  order. Or pick player 1-6 to always follow it.
- **Network**: the interface the players are on, or **Any**.
- **Join as virtual player 7**: by default the plugin only listens to
  broadcasts (keep-alives on port 50000, beats and the mixer's on-air
  channels on 50001), which needs nothing from the network. Players report
  which deck is master only in status packets sent to devices that join
  the network, so following the master needs this. Without it, the on-air
  deck (with a DJM connected) or a playing deck is followed.

Running on the same computer as rekordbox: rekordbox (and Pioneer's PRO
DJ LINK service, which comes with its drivers) opens the Pro DJ Link ports
without sharing them, so the plugin can't listen there; the status line
names the program holding the port. Use Ableton Link instead: turn on
**LINK** in rekordbox, and press the **LINK** button on each deck you play,
and the clock follows it. Pro DJ Link is for when OBS
runs on its own computer on the players' network. If only the keep-alive
port (50000) is taken, the plugin still follows beats, without device
names.

`prodj-probe` (built with the plugin; no OBS needed) lists interfaces and
prints the beats of the player it would follow, with the same options.

### Audio

The tempo clock can follow the beat of any OBS audio source: a DJ mixer's
line in, a microphone in the room, desktop audio, a media source. Choose
it in the tempo settings under **Audio** (none by default, which is off).

- The detector looks for onsets (weighted toward kicks and bass), finds
  the tempo between 70 and 180 BPM and tracks the beat's phase. It needs
  about 8 seconds of music to lock on, and follows tempo changes within a
  few seconds.
- The beat drives the clock only while the detector is sure of it, so a
  quiet room, noise or a breakdown don't: the clock carries on at the last
  tempo. **Sensitivity** sets how sure it must be; raise it for quiet or
  busy music, lower it if noise moves the clock.
- The status shows the source, the tempo and the confidence. Other inputs
  (Pro DJ Link, Ableton Link, MIDI clock) win over audio when present.
- The source is kept by its ID, so renaming it is fine; if it is deleted
  the input waits for it. It is analyzed whether or not it is muted in
  OBS.
