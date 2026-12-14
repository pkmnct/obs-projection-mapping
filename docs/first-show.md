# Your first show

About five minutes, from a fresh OBS to visuals pulsing in time with your music.

You will use three docks:

- **VJ Mixer**: your channels (CH 1, CH 2 ...), one lane each, with a live preview, a fader and effects.
- **VJ Library**: the videos and visuals you can drop onto a channel.
- **Tempo**: the beat clock that makes everything move in time.

## 1. Run Quick Setup

The first time OBS starts with the plugin, **Quick Setup** opens. Open it again whenever you like from
**Tools > Projection Mapping Setup Wizard...**. It asks five things:

| Page | What to choose |
| --- | --- |
| 1. The VJ Mixer | Leave "Arrange the plugin's docks" ticked. |
| 2. Music for the beat | The audio carrying your music: *Desktop Audio* if you play music on this computer, your DJ mixer's line-in, or a microphone. Or *None* if your DJ software shares its tempo (next page). |
| 3. Tempo | Where the tempo comes from: [rekordbox on this computer](tempo-sync.md#rekordbox-on-the-same-computer), [CDJs/XDJs on a network](tempo-sync.md#cdjs-and-xdjs-on-a-network), another Link app, a MIDI clock, only the audio, or nothing yet. |
| 4. Your clips | A folder of video loops. They are added to the library for you. Skip it for now if you like. |
| 5. A demo to start with | Leave ticked: four colour layers that pulse on the beat, so you can see it all working. |

Press **Set me up**. The wizard never changes your existing scenes, and it does not change what is going out of OBS.

![Quick Setup, tempo page](images/wizard-tempo.svg)

## 2. See it move

Look at the **VJ Mixer** dock. Each lane has a live preview. With the demo loaded, CH 1 to CH 4 pulse. If the
**Tempo** dock shows a BPM, they pulse on your music's beat. If nothing is driving the tempo yet it runs at 120 BPM:
click **Tap** in time with the music to set it.

![The VJ docks after Quick Setup](images/mixer-docks.svg)

Move a lane's fader to change that channel's opacity. Try a snapshot: set a look you like, then press **+ Save** in the
snapshot bar to save it, and click it later to bring everything back.

## 3. Load your own clips

If you picked a clip folder, its videos are tiles in the **VJ Library** dock. To load one, **drag the tile onto a
lane**, or click a lane and double-click the tile. To add more: **+** in the library, then **Clip** (a video that plays
in time with the beat) or **Media Source**. How to prepare loops that lock to the beat is in
[Clips and codecs](clips-and-codecs.md).

## 4. Put it on air

Nothing you did so far goes out to your stream or projector. The channels live in a scene called **VJ Mix**.
When you are ready, click that scene in OBS's **Scenes** dock (in Studio Mode it is waiting in the preview;
press **Transition**).

To send it to projectors or screens, continue with [Projection mapping](projection-mapping.md).

## 5. Take control

- A MIDI controller: [MIDI controllers](midi-controllers.md).
- Panic buttons: **Blackout** in the *VJ Master* dock fades to black. **Ctrl+Shift+F12** turns the projector outputs off.
- Hotkeys for blackout and snapshots 1 to 8 are in OBS **Settings > Hotkeys** (search "VJ Mixer").

## If something is missing

- *Grid* and *Distort* greyed out: the free obs-shaderfilter plugin is not installed ([Install](install.md)).
- Nothing pulsing to the music: see [Tempo sync](tempo-sync.md) and [Troubleshooting](troubleshooting.md#the-visuals-do-not-follow-the-music).
- Wizard said it could not set up: scenes with the mixer's names (`VJ Library`, `CH 1`...) already exist. Run it in a new
  scene collection (**Scene Collection > New**).

Next: [Tempo sync](tempo-sync.md), [Clips and codecs](clips-and-codecs.md), [Projection mapping](projection-mapping.md).
