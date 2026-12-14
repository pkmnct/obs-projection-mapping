# OBS Projection Mapping

**A free VJ rig inside OBS Studio.** Mix video loops and generative visuals on channels with faders, effects and snapshots;
lock them to the beat of rekordbox, CDJs, Ableton Link or just the music; control it all from a MIDI controller; and map
the picture onto projectors and screens.

![VJ Mixer lanes pulsing in time, with a projector output](docs/images/hero.svg)

- **VJ Mixer**: channels, library, master fader, blackout, snapshots, chroma key, grid and distort.
- **Beat clock**: follows rekordbox (Ableton Link), Pioneer CDJ/XDJ (Pro DJ Link), MIDI clock or the audio itself.
- **Clips**: video loops that stay on the beat, with analysis of their tempo.
- **Projection mapping**: cut the OBS canvas into slices, one per projector or screen.
- **MIDI controllers**: learn any control; Akai MPD24 and generic profiles built in.

Windows 10/11 and macOS 13+ (Apple Silicon), OBS Studio 32.2 or newer. Free and open source (GPL-3.0).

## Quick start (5 minutes)

You do not need to know OBS.

1. **Install OBS Studio** from [obsproject.com](https://obsproject.com) if you do not have it.
2. **Install the plugin.** From the [latest release](https://github.com/pkmnct/obs-projection-mapping/releases/latest) get the
   **`-setup.exe`** (Windows) or **`.pkg`** (macOS) and run it. ([Details and zip install](docs/install.md))
3. **Start OBS.** The **Quick Setup** window opens by itself. Press **Next** through five short questions
   (it picks sensible defaults), leave *Load the demo set* ticked, then press **Set me up**.
   (Reopen it any time: **Tools > Projection Mapping Setup Wizard...**.)
4. **Watch it move.** The VJ Mixer lanes pulse. Click **Tap** in the Tempo dock in time with your music.
5. **Sync to your DJ software.** rekordbox on the same computer: turn on **LINK** in rekordbox *and on each deck you play*.
   More options: [Tempo sync](docs/tempo-sync.md).
6. **Load your clips**: drag tiles from the VJ Library onto a lane. ([Clips and codecs](docs/clips-and-codecs.md))

![Quick Setup wizard](docs/images/wizard-tempo.svg)

## Guides

| | |
| --- | --- |
| [Install](docs/install.md) | Installers, zip, portable OBS, macOS |
| [Your first show](docs/first-show.md) | Mixer, library, tempo, going live |
| [Tempo sync](docs/tempo-sync.md) | rekordbox, CDJs, Ableton Link, MIDI clock, audio |
| [Clips and codecs](docs/clips-and-codecs.md) | Beat-locked loops, HAP, ProRes |
| [Projection mapping](docs/projection-mapping.md) | Projectors and screens |
| [MIDI controllers](docs/midi-controllers.md) | Learn, profiles, banks |
| [Troubleshooting](docs/troubleshooting.md) | Firewall, ports held by rekordbox, Link peers... |
| [Reference](docs/README.md#reference) | Every setting in detail |

## Help and feedback

Something not working? Read [Troubleshooting](docs/troubleshooting.md), then
[open an issue](https://github.com/pkmnct/obs-projection-mapping/issues/new/choose). Ideas are welcome too.
To build it or contribute code: [CONTRIBUTING.md](CONTRIBUTING.md).

## License

GPL-3.0, see [LICENSE](LICENSE). Bundles
[Ableton Link](https://github.com/Ableton/link) (GPL-2.0-or-later, used
under GPL-3.0) and [libremidi](https://github.com/celtera/libremidi). The Windows installer can also install
[obs-shaderfilter](https://github.com/exeldro/obs-shaderfilter) (GPL-2.0) by Exeldro.
