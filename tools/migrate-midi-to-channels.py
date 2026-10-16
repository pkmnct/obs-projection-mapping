#!/usr/bin/env python3
"""Retarget obs-midi-mg bindings from "N - <source>" sources to VJ Mixer channels.

Before the VJ Mixer, each fader and knob drove a filter on one source,
picked by an "N - " name prefix. With the mixer, the hardware binds to
stable channel scenes instead:

  fader (drives opacity)   ->  source "CH N",    filter "Opacity"
  knob  (drives hue_shift) ->  source "CH N FX", filter "Color Correction"

What it does:
  - backs up the config next to itself with a timestamp suffix
  - rewrites enabled bindings whose action targets "Color Correction" or
    "Opacity" on an "N - " source (a binding that drives hue counts as a
    knob; one that drives only opacity counts as a fader)
  - drops a knob's opacity field (now the fader's job) and a fader's
    other fields, with a note when one was MIDI-driven
  - disables bindings left duplicated, i.e. the same control on the same
    target (such as a second fader binding added as a workaround)
  - leaves disabled bindings and everything else (master effects on the
    mix scene, other sources) alone
  - prints a diff

Run it with OBS closed, against a copy of the config (the portable dev
OBS), never the installed one:

  python tools/migrate-midi-to-channels.py <rundir>/config/obs-studio/plugin_config/obs-midi-mg/obs-midi-mg-config.json

Use --dry-run to only print the diff.
"""

import argparse
import copy
import datetime
import difflib
import json
import os
import re
import shutil
import subprocess
import sys

PREFIX = re.compile(r"^(\d{1,2}) - ")
FILTERS = {"Color Correction", "Opacity"}
FILTER_CATEGORY = 11  # obs-midi-mg: filter actions
CUSTOM_SETTINGS = 4  # obs-midi-mg: filter sub-action "custom settings"
MIDI_DRIVEN = 2  # field state: value follows the MIDI message


def refuse(message):
    print(f"error: {message}", file=sys.stderr)
    sys.exit(2)


def is_under(path, root):
    try:
        return os.path.commonpath([os.path.normcase(path), os.path.normcase(root)]) == os.path.normcase(root)
    except ValueError:  # different drives
        return False


def running_obs_paths():
    """Executable paths of running obs64 processes (Windows), or []."""
    if os.name != "nt":
        return []
    try:
        out = subprocess.run(
            ["powershell", "-NoProfile", "-Command", "Get-Process obs64 -ErrorAction SilentlyContinue | ForEach-Object { $_.Path }"],
            capture_output=True,
            text=True,
            timeout=30,
        ).stdout
    except (OSError, subprocess.SubprocessError):
        return []
    return [line.strip() for line in out.splitlines() if line.strip()]


def check_path(config):
    appdata = os.environ.get("APPDATA")
    if appdata and is_under(config, os.path.realpath(appdata)):
        refuse(f"{config} is under %APPDATA%, the installed OBS's config. Run this against a portable copy.")
    if not os.path.isfile(config):
        refuse(f"{config} does not exist")
    # A portable rundir: <rundir>/config/obs-studio/plugin_config/obs-midi-mg/<file>.
    rundir = os.path.dirname(config)
    for _ in range(4):
        rundir = os.path.dirname(rundir)
    for exe in running_obs_paths():
        if is_under(os.path.realpath(exe), rundir):
            refuse(f"OBS is running from {os.path.dirname(exe)}; close it first (it rewrites this file on exit)")


def driven(field):
    return isinstance(field, dict) and field.get("state") == MIDI_DRIVEN


def message_key(binding):
    """The physical control a binding listens to."""
    keys = []
    for m in binding.get("messages", []):
        keys.append(
            (
                m.get("device"),
                (m.get("type") or {}).get("string"),
                (m.get("channel") or {}).get("number"),
                (m.get("note") or {}).get("number"),
            )
        )
    return tuple(keys)


def retarget(action, notes, label):
    """Rewrites one action in place; returns its new (source, filter) or None."""
    if action.get("category") != FILTER_CATEGORY or action.get("sub") != CUSTOM_SETTINGS:
        return None
    if action.get("filter") not in FILTERS:
        return None
    match = PREFIX.match(action.get("source", ""))
    if not match:
        return None
    channel = int(match.group(1))
    fields = action.get("json") or {}

    if driven(fields.get("hue_shift")):
        # A knob: hue on the channel's FX scene.
        if driven(fields.get("opacity")):
            notes.append(f"{label}: also drove opacity; dropped (the CH {channel} fader owns opacity now)")
        fields.pop("opacity", None)
        action["source"] = f"CH {channel} FX"
        action["filter"] = "Color Correction"
    elif driven(fields.get("opacity")):
        # A fader: the channel's Opacity filter, which sets nothing else.
        dropped = [k for k, v in fields.items() if k != "opacity" and driven(v)]
        if dropped:
            notes.append(f"{label}: also drove {', '.join(dropped)}; dropped")
        action["json"] = {"opacity": fields["opacity"]}
        action["source"] = f"CH {channel}"
        action["filter"] = "Opacity"
    else:
        return None
    return (action["source"], action["filter"])


def migrate(config):
    notes = []
    changed = []
    for collection in config.get("collections", []):
        seen = {}
        for binding in collection.get("bindings", []):
            label = f"{collection.get('name', '?')} / {binding.get('name', '?')}"
            if not binding.get("enabled", True):
                continue
            targets = []
            for action in binding.get("actions", []):
                old = (action.get("source"), action.get("filter"))
                target = retarget(action, notes, label)
                if target:
                    targets.append(target)
                    changed.append(f"{label}: {old[0]} / {old[1]}  ->  {target[0]} / {target[1]}")
            if not targets:
                continue
            key = (message_key(binding), tuple(targets))
            if key in seen:
                binding["enabled"] = False
                notes.append(f"{label}: duplicates {seen[key]}; disabled")
            else:
                seen[key] = binding.get("name", "?")
    return changed, notes


def pretty(config):
    return json.dumps(config, indent=2, sort_keys=True, ensure_ascii=False).splitlines(keepends=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("config", help="path to obs-midi-mg-config.json in a portable OBS config")
    parser.add_argument("--dry-run", action="store_true", help="print the diff without writing")
    args = parser.parse_args()

    path = os.path.realpath(args.config)
    check_path(path)

    with open(path, encoding="utf-8") as f:
        original = json.load(f)
    config = copy.deepcopy(original)
    changed, notes = migrate(config)

    sys.stdout.writelines(difflib.unified_diff(pretty(original), pretty(config), "before", "after"))
    print()
    print(f"{len(changed)} action(s) retargeted:")
    for line in changed:
        print(f"  {line}")
    if notes:
        print("Notes:")
        for line in notes:
            print(f"  {line}")

    if args.dry_run or config == original:
        print("Nothing written." if config == original else "Dry run: nothing written.")
        return

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    backup = f"{path}.{stamp}.bak"
    shutil.copy2(path, backup)
    # obs-midi-mg writes compact JSON with sorted keys; keep that.
    with open(path, "w", encoding="utf-8", newline="") as f:
        json.dump(config, f, separators=(",", ":"), sort_keys=True, ensure_ascii=False)
    print(f"Backed up to {backup}")
    print(f"Wrote {path}")


if __name__ == "__main__":
    main()
