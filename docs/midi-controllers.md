# MIDI controllers

The VJ Mixer reads MIDI itself, so there is nothing to install or map in OBS first. Controls bind to *mixer* controls
("CH 3 opacity", "Blackout", "Snapshot 2"), never to a particular source, so swapping what is loaded never breaks a mapping.

## Get going

1. Plug in your controller **before** starting OBS, or just plug it in (it is noticed).
2. Open **VJ Mixer** and click **MIDI...**. Pick your controller's *profile*, or **Generic**. **Akai MPD24** is built in.
   Choose its input port(s) (an activity light shows messages arriving).
3. Move a fader. The matching lane's opacity should follow. A **dot** on a control means MIDI drives it.

![The MIDI dialog](images/midi-dialog.svg)

## Map anything: MIDI learn

Right-click any lane control, master control or snapshot button, choose **Learn MIDI...**, then move the control on your
controller. **Forget MIDI** removes it. Press Escape to cancel.

## Good to know

- **Soft takeover:** if a value changed elsewhere (you clicked, recalled a snapshot, or changed bank) a fader does nothing
  until it reaches that value, so nothing jumps. The lane says "Pick up: fader at 40%".
- **Banks:** with 6 strips and a bank size of 6, the next bank reaches CH 7 to CH 12.
- **Coming from obs-midi-mg?** **MIDI... > Mappings > Import from obs-midi-mg...**, then turn those bindings off in
  obs-midi-mg so nothing acts twice.
- On Windows, a MIDI port normally opens in only one program unless Windows MIDI Services (Windows 11) is installed. If
  another program holds your controller, close it. See [Troubleshooting](troubleshooting.md#my-midi-controller-does-nothing).
- Your controller not listed? Profiles are small JSON files you can write and share:
  [MIDI reference](reference/midi.md). The built-in `midi-probe` tool shows what a controller sends.

All options: [MIDI reference](reference/midi.md).
