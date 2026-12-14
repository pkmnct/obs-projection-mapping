# Troubleshooting

First, the log: in OBS choose **Help > Log Files > View Current Log** and search for `[projection-mapping]`. It says what
the plugin did and why not. Attach it when you [report a problem](https://github.com/pkmnct/obs-projection-mapping/issues/new/choose).

## The plugin is not in OBS

*Tools should have "Projection Mapping Setup Wizard...". It does not.*

- OBS older than 32.2? Update OBS.
- **Portable OBS** ignores `C:\ProgramData\obs-studio\plugins`. Use the installer's *portable* choice, or copy the files into
  OBS's own folders ([Install](install.md#installing-by-hand-zip)).
- Installed by hand? The DLL must be exactly at `...\plugins\obs-projection-mapping\bin\64bit\obs-projection-mapping.dll`.
- The log says *another copy of this plugin is already loaded*: you have two installs. Delete one.
- Windows blocked the downloaded zip: right-click the zip > **Properties** > tick **Unblock**, then extract again.
- macOS: see [Install](install.md#macos); an un-notarized zip needs the `xattr` command.

## Windows says "Windows protected your PC" / macOS "cannot verify"

The installer is not yet signed with a paid certificate. Windows: **More info > Run anyway**. macOS: right-click the
`.pkg` > **Open**, or **System Settings > Privacy & Security > Open Anyway**.

## Quick Setup did not appear / I closed it

It opens once. Reopen it from **Tools > Projection Mapping Setup Wizard...**.

## The wizard or VJ Mixer "Set up" stops with a message

Scenes with the mixer's names already exist (`VJ Library`, `CH 1`, `CH 1 FX`...), or `VJ Mix` has sources in it. Nothing was
changed. Rename or remove those scenes, choose another mix scene in the mixer **Settings...**, or set up in a new scene
collection (**Scene Collection > New**).

## Grid and Distort are greyed out

They need the free **obs-shaderfilter** plugin. The Windows installer offers it; otherwise
[download it](https://github.com/exeldro/obs-shaderfilter/releases/latest), install, restart OBS. The mixer's settings must point
at the plugin's grid and distort shader files; they default to the ones that come with the plugin.

## The visuals do not follow the music

Look at the **Tempo** dock: what does it say next to the BPM?

- **Nothing live / Internal:** no input is driving. Pick one in [Tempo sync](tempo-sync.md), or tap.
- **Follow** is set to an input that is not live. Set it to **Auto**.
- Beat is early or late: **Resync** (now is beat 1), or **<** / **>** to nudge.
- Tempo is half or double: tap it, or use the clip's **BPM multiplier**.

### Ableton Link sees no peers

*The Tempo dock shows "Ableton Link: 0 peers", or the BPM does not move.*

- **rekordbox:** turn on **LINK** in the top bar **and** press **LINK** on each deck you are playing. Both are needed.
- Other app: Link must be on there. It needs to be playing/connected to a tempo, not just open.
- **Firewall:** the first time Link starts, Windows asks to allow OBS (and rekordbox). Tick **Private networks** and click
  **Allow**. If you missed it: Windows Security > Firewall & network protection > **Allow an app through firewall**. Link
  finds other apps with UDP broadcasts (port 20808).
- Link works across the same computer and the same local network. A network marked **Public** in Windows blocks it: set it
  to **Private**. VPNs and virtual network adapters can hide peers; turn the VPN off.
- On macOS, allow incoming connections for OBS if asked, and Local Network access in **System Settings > Privacy & Security**.

### Pro DJ Link says a port is held / listens but sees nothing

- **On the same computer as rekordbox this cannot work:** rekordbox (and Pioneer's PRO DJ LINK service that comes with its
  drivers) holds the ports 50000/50001. The Tempo settings name the program holding it. Use **Ableton Link** instead
  ([guide](tempo-sync.md#rekordbox-on-the-same-computer)).
- OBS on a second computer: connect it to the players' network, choose that network under **Network**, and allow OBS through
  the firewall (Private networks).
- Players only send beats while playing tracks analysed by rekordbox.
- To follow the master deck, tick **Join as virtual player 7**. A network with six players has no free slot.

### Audio detection does not lock

It needs about 8 seconds of music with a clear kick. Check the right source is chosen and not silent. Raise **Sensitivity**
for quiet or busy music, lower it if noise moves the tempo. Other inputs (Link, Pro DJ Link, MIDI clock) win over audio.

## Clips stutter or are not on the beat

- Convert to **HAP**, **ProRes** or **DNxHR**, or re-encode H.264 with `-g 15`: [Clips and codecs](clips-and-codecs.md#codecs).
- Shorten the loop or use fewer clips: memory. The clip's properties say whether it is cached or streaming.
- No BPM set: click **Analyze** in the clip's properties, or type it, then **Save to sidecar**.
- Clip is on the wrong beat: set its **Downbeat**; use **Resync** on the Tempo dock.

## Projector shows nothing / I cannot get out of the output windows

**Ctrl+Shift+F12** turns the outputs off. Check the display is set to **Extend**, then **Tools > Projection Mapping Editor >
Set up displays** and **Identify**. Set OBS **Settings > Video > Common FPS Values** to 60 if motion judders.

## My MIDI controller does nothing

- **VJ Mixer > MIDI...**: is the right port ticked and does its light flash when you move a control?
- Another program (a DAW, obs-midi-mg) may hold the port. On Windows without Windows MIDI Services only one program can
  open it: close the other.
- Pick the **Generic** profile, or use **Learn MIDI...** on the control.

## Still stuck

Open an [issue](https://github.com/pkmnct/obs-projection-mapping/issues/new/choose) with what you did, what you expected, and
the log file.
