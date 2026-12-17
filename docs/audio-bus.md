# The audio bus (for developers)

Everything audio-reactive listens through `pm::audio::Feed` (`src/plugin/audio/audio-feed.hpp`). Each input is
captured once. One OBS capture callback feeds:

| Consumer | API | Thread |
| --- | --- | --- |
| Band modulation (Beat / Audio Modulate) | `read(cursor, fn)`: a power spectrum every 10 ms | caller |
| Beat detection (tempo `AudioInput`) | `addBlockListener(fn(mono, count, rate, ns))` | the feed's worker |
| Visualizers (MilkDrop) | `readStereo(cursor, out, maxFrames)`: interleaved stereo | caller |

## Keys

| Key | Input |
| --- | --- |
| `""` or `"mix:1"` | the master mix (OBS output track 1); both name the same feed |
| `"mix:2"` .. `"mix:6"` | another output track |
| `"<uuid>"` | an OBS source with audio, by UUID |
| `"line:<device id>"` | an input device. The feed creates and owns a private `wasapi_input_capture` / `coreaudio_input_capture` / `pulse_input_capture` for it. |

`Feed::allChoices()` lists them for a picker. It shows the master mix, then sources, then a disabled heading, then
devices. `pm::audio::fillSourceCombo` fills a `QComboBox` with that list, and `InputPanel` shows an input's meter and
settings.

## Why a line-in never reaches the stream

The line-in's capture source is **private**. It is not in the scene collection, OBS's mixer or `obs_enum_sources`.
It is also in **no scene and no output channel**.

- Its capture callbacks still fire. `obs_source_output_audio` → `source_output_audio_data` →
  `source_signal_audio_data` runs for every source that outputs audio, whether it is private or active.
- It is never mixed. `audio_callback` (libobs `obs-audio.c`) only makes root nodes of sources under a view's
  channels. Every audio source is rendered, but only root nodes are mixed into the tracks, so this one reaches no
  stream, recording or monitor.
- To be safe anyway, its mixer tracks are set to 0 and its monitoring to none.

A public source would show in OBS 32's mixer only when pinned (`mixer_pinned` private setting). Its sync offset
does not apply to capture callbacks either, because they get the pre-offset data. So a public source gains nothing
and could be dragged into a scene by mistake. The plugin's panel gives the meter, gain and offset instead.

## Conditioning

`core/audio-input.hpp` holds the per-input settings, stored in `audio-inputs.json`. The feed applies them in the
capture callback, before any consumer sees the audio:

- **Channel pair**: all channels (even ones averaged into the left, odd ones into the right), or 1/2, 3/4, and so on.
  On macOS a line-in's pair is mapped by CoreAudio's per-device channel map (`enable_downmix` off,
  `output-<device>-<n>`), so it arrives as 1/2. On Windows the pair is picked from what OBS delivers, which is
  OBS's speaker layout. In stereo, the device's other channels are already mixed in (see `docs/line-in.md`).
- **Mode**: stereo, mono sum, left only or right only.
- **Gain**: -24 to +24 dB.
- **Visual offset**: -500 to +500 ms.
  - Positive: holds spectrum frames and raw audio back, and delays block times.
  - Negative: moves only block times, so the beat clock leads.

## Switching MilkDrop's `audio-bus` to the feed

The `milkdrop-source` branch has its own bus, `src/plugin/visualizer/audio-bus.*` (`AudioTap`, `AudioBus`). To move
it onto the feed:

1. **Keys.** In `milkdrop-source.cpp`, fill the *Audio* list with `pm::audio::Feed::allChoices()`. Add header items
   with `obs_property_list_item_disable`, as `beat-modulate-filter.cpp` does. That adds line-in for free. Map saved
   values when settings load:
   - `"source:<uuid>"` → `"<uuid>"`
   - `"mix:<n>"` stays as it is (`Feed::acquire` treats `"mix:1"` as `""`)

   Change the default from `AudioBus::mixKey(1)` to `""` (or keep `"mix:1"`).
2. **Acquire.** Replace `AudioBus::acquire(key)` with `pm::audio::Feed::acquire(key)`, and
   `std::shared_ptr<AudioTap>` with `std::shared_ptr<pm::audio::Feed>` in `milkdrop-source.cpp` and
   `projectm-renderer.cpp` (`setAudio`, the render thread's copy).
3. **Reads.** In `projectm-renderer.cpp`:
   - `tap->ring().written()` → `feed->stereoWritten()`
   - `tap->ring().readSince(audioCursor, pcm.data(), maxPcm)` → `feed->readStereo(audioCursor, pcm.data(), maxPcm)`

   They behave the same: interleaved L R, only the newest `maxFrames` when behind, and a new reader starts at the
   latest audio. Also:
   - `tap->sampleRate()` → `feed->sampleRate()`
   - `live()` → `hasAudio()`
   - `displayName()` → `displayName()`. The feed's returns "Master mix" / "Line in: ..." rather than "Output mix
     (track 1)", and is empty while a source is missing, as before.
4. **Attaching.** Drop the `tap->ensureAttached()` polling (`milkdrop-source.cpp`, about line 215). The feed's worker
   re-attaches a missing source every 500 ms.
5. **Mute.** `AudioTap` skips audio while its source is muted. The feed ignores mute, as the tempo input and audio
   modulation always have, so a muted line-in or booth source still drives visuals. To keep the old behaviour, check
   `obs_source_muted` in MilkDrop. Don't add it to the feed: the beat clock must not stop when someone mutes a
   monitor source.
6. **Delete** `audio-bus.hpp/.cpp` and their CMake entries. `AudioRing` in `core/visualizer.hpp` is then unused and
   can go too, with its tests. `pm::audio::StereoRing` (`core/audio-input.hpp`, tested in
   `tests/audio-input-tests.cpp`) takes its place.
7. **Levels.** Surround folds into stereo the same way: an average of the even and of the odd channels.
   `AudioRing` summed and scaled by 2/channels, which gives the same result for an even channel count. Mono sources
   come out on both sides in both.

After the switch, a visualizer, a Beat Modulate filter and the tempo input on the same line-in share one capture.
They also share its gain, channels and offset.
