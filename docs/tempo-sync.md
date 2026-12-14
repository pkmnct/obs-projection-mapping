# Tempo sync

The plugin runs one **beat clock**. Clips, the *Beat Modulate* filter and snapshot launches all follow it. It can take
its tempo and beat from your DJ gear or software, from the audio itself, or just tap.

Open the **Tempo** dock (**Docks > Tempo**) to see the BPM, the input in charge and the beat in the bar (beat 1 is
marked). **Follow: Auto** (the default) uses the first live input, in this order: Pro DJ Link, Ableton Link, MIDI clock,
audio. With nothing live it keeps the last tempo.

![The Tempo dock](images/tempo-dock.svg)

Which one do I use?

| You play with | Use |
| --- | --- |
| rekordbox on the same computer as OBS | [Ableton Link](#rekordbox-on-the-same-computer) |
| CDJs / XDJs, OBS on another computer on their network | [Pro DJ Link](#cdjs-and-xdjs-on-a-network) |
| Ableton Live, Traktor, Serato, a Link phone app | [Ableton Link](#ableton-link-apps) |
| A DJ mixer, drum machine or DAW that sends MIDI clock | [MIDI clock](#midi-clock) |
| Anything else (vinyl, any mixer) | [Listen to the audio](#just-listen-to-the-music) |

The Quick Setup wizard sets all of these up for you. This page is what it does, and what to do on the DJ side.

## rekordbox on the same computer

rekordbox and OBS can share the tempo with **Ableton Link**. (Pro DJ Link will not work on the same computer: rekordbox
holds its network ports. The Tempo settings say which program is holding them.)

1. In rekordbox, turn on **LINK** in the top bar.
2. **On every deck you play, press that deck's LINK button too.** Both must be on. This is the step people miss.
3. In OBS the Tempo dock shows **Ableton Link** and rekordbox's tempo, and the beat marker follows the downbeat.

If the BPM does not appear: the plugin must be *Following* Auto or Ableton Link; and OBS and rekordbox must be allowed
through the firewall on a **private** network ([Troubleshooting](troubleshooting.md#ableton-link-sees-no-peers)).

![rekordbox with LINK turned on](images/rekordbox-link.svg)

## CDJs and XDJs on a network

OBS runs on a **separate computer** connected to the same network as the players (through a switch or the DJ mixer's
network ports).

1. **Docks > Tempo > Settings...**, then in *Pro DJ Link* tick **Listen for Pioneer CDJ/XDJ players**. (It is off by default: listening opens
   network ports, and the Windows firewall asks about it. Click **Allow**.)
2. **Network**: pick the interface the players are on, or leave *Any*.
3. **Follow**: *Auto* follows the tempo master deck, else the on-air deck, else any playing deck.
   To always follow one player, pick it.
4. Tick **Join as virtual player 7** (to follow the master) if you want to follow the *master* deck (players only report that to devices that
   have joined the network). It takes a player ID slot: on a full six-player network it may not fit.

Players only send beats while playing tracks that **rekordbox analysed**.

## Ableton Link apps

Ableton Live, Traktor, Serato and many phone apps use Link. Turn on Link in that app. Apps on the same network
(or the same computer) join automatically; OBS follows their tempo and beat. While **Send tempo changes to the session**
is on (the default) and OBS has no other input, tapping a tempo in OBS sets the whole session.

## MIDI clock

For a device that sends MIDI clock: **Tempo > Settings...**, *MIDI clock*, and choose its input port. Clock needs to be
running (play on the device). On Windows without Windows MIDI Services a MIDI port can usually be opened by only one
program, so a clock port cannot also be a controller.

## Just listen to the music

**Tempo > Settings... > Audio**, pick any OBS audio source: desktop audio, a DJ mixer's line-in, a microphone in the room.
It needs about 8 seconds of music and a clear kick drum, and it only takes control while it is sure of the beat. Use
**Sensitivity** to tune it: higher for quiet or busy music, lower if noise moves the clock.

## Fixing the beat

- **Tap**: tap in time. The first tap is beat 1.
- **Resync**: *now* is beat 1. **<** and **>** nudge the beat earlier or later.
- Wrong half or double tempo (say 65 instead of 130)? In the *Clip* source use **BPM multiplier**; for the clock, tap it.
- These are also hotkeys (OBS **Settings > Hotkeys**, search "Tempo") and MIDI targets.

## Make things move on the beat

- **Beat Modulate** (right-click any source > **Filters** > **+** > *Beat Modulate*): pulses opacity, brightness or zoom
  with the beat, or any numeric setting of the source or another filter. See [the reference](reference/tempo.md#beat-modulate-filter).
- **Clip** sources lock a video loop to the beat: [Clips and codecs](clips-and-codecs.md).
- **Launch** (Tempo dock): snapshot recalls wait for the next beat or bar, so changes land on time.

More detail: [Tempo reference](reference/tempo.md).
