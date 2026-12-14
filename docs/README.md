# Documentation

Guides for VJs. You do not need to know OBS: each guide says where to click.

| I want to... | Read |
| --- | --- |
| Install the plugin | [Install](install.md) |
| Get something on screen, in time with the music | [Your first show](first-show.md) |
| Make the visuals follow rekordbox, CDJs or Ableton | [Tempo sync](tempo-sync.md) |
| Use my own video loops | [Clips and codecs](clips-and-codecs.md) |
| Send the picture to projectors and screens | [Projection mapping](projection-mapping.md) |
| Use a MIDI controller | [MIDI controllers](midi-controllers.md) |
| Fix something that is not working | [Troubleshooting](troubleshooting.md) |

## Reference

Every setting and behaviour, for when you want the details.

- [VJ Mixer](reference/vj-mixer.md)
- [Tempo: the clock, its inputs, Beat Modulate, the scripting API](reference/tempo.md)
- [Clips](reference/clips.md)
- [MIDI controllers and profiles](reference/midi.md)
- [Projection mapping](reference/projection-mapping.md)
- [Roadmap](reference/roadmap.md)

## For maintainers

- [Releasing, code signing and notarization](maintainers/releasing.md)
- [Screenshots and GIFs still to be taken](images/README.md)
- [Contributing](../CONTRIBUTING.md)

## Adding a feature to these docs

Each feature gets a plain-language guide at the top level of `docs/` (what it
is for, a five-line "try it" and the common problems) and its details under
`docs/reference/`. Then link it from the table above, from
[Your first show](first-show.md) if a new VJ should know about it, and add the
usual problems to [Troubleshooting](troubleshooting.md). The pages below are
where features that are still on other branches slot in:

- **Clip library and groups** → [Your first show](first-show.md#load-your-own-clips), [reference/vj-mixer.md](reference/vj-mixer.md)
- **HAP playback** → [Clips and codecs](clips-and-codecs.md#codecs), [reference/clips.md](reference/clips.md)
- **MilkDrop visualizers** → a new `milkdrop.md` guide, linked here and from [Your first show](first-show.md)
- **Audio modulation and blend modes** → [reference/tempo.md](reference/tempo.md) and [reference/vj-mixer.md](reference/vj-mixer.md)
