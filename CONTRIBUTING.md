# Contributing

Thanks for helping. You can contribute without writing code:

- **Try it and report what confused you.** Use the [issue templates](https://github.com/pkmnct/obs-projection-mapping/issues/new/choose).
  The audience is VJs who do not know OBS, so "I could not find X" is a real bug.
- **Improve the docs** in [`docs/`](docs/README.md): guides are plain-language and say where to click; details go under
  `docs/reference/`. Real screenshots are wanted: see [docs/images/README.md](docs/images/README.md).
- **Share a controller profile** (see [docs/reference/midi.md](docs/reference/midi.md)).

For code changes, open an issue first for anything big, branch from `main`, keep a pull request to one topic, and run the
tests (below). A new feature needs a guide page, reference details and a troubleshooting entry (see "Adding a feature to
these docs" in [docs/README.md](docs/README.md)), and a new first-run choice belongs in the setup wizard.


## Layout

- `src/core/` - geometry and data models (mapping, VJ mixer, MIDI), no OBS
  or Qt dependency (unit tested)
- `src/plugin/` - OBS module: dock, output windows, renderer, persistence
- `src/plugin/mixer/` - VJ Mixer: channel manager, dock, preview atlas
- `src/plugin/tempo/` - the tempo service and its inputs (Pro DJ Link)
- `src/plugin/midi/` - MIDI input (libremidi), routing to the mixer, the
  MIDI dialog, profiles and import from obs-midi-mg
- `src/plugin/onboarding/` - the first-run setup wizard (reuses `ChannelManager::setUp`, the tempo service and the dock layout code)
- `src/plugin/clip/` - the Clip source: FFmpeg decoding (OBS's own
  libraries), the frame cache and clip analysis
- `data/effects/projection.effect` - slice mapping shader
- `data/midi-profiles/` - built-in controller profiles
- `data/shaders/` - grid and distort shaders for the mixer (used through obs-shaderfilter)
- `installer/` - the Windows installer (Inno Setup) and macOS `.pkg` scripts
- `docs/` - user guides and reference
- `tests/` - core tests, and save/load tests (layout, mixer, MIDI) against
  libobs
- `tools/` - `midi-probe` (lists MIDI ports and prints messages, no OBS
  needed), `prodj-probe` (prints the beats of Pro DJ Link players)
- `scripts/setup-obs-sdk.ps1`, `scripts/setup-obs-sdk.sh` - fetch and build the OBS SDK into `.deps` (Windows, macOS)
- `buildspec.json` - the OBS version the plugin builds against

Platform code is split by file: `monitors-windows.cpp` / `monitors-macos.cpp`
(display identity), and the `#ifdef`s in `output-window.cpp` with
`output-window-macos.mm` (window placement and level).

## Requirements

### macOS

- macOS 13 or newer, Xcode (OBS requires the Xcode generator) with its
  first-launch components installed, CMake 3.28 or newer, Git

```
scripts/setup-obs-sdk.sh
cmake --preset macos
cmake --build --preset macos
ctest --test-dir build_macos -C RelWithDebInfo --output-on-failure
cmake --install build_macos --config RelWithDebInfo --prefix ~/Library/Application\ Support/obs-studio/plugins
```

The build is ad-hoc signed so it loads locally. The SDK is built for the
host architecture (`--arch x86_64` for Intel).

### Windows

- Windows 10 or 11, x64
- Visual Studio 2026 with the "Desktop development with C++" workload and
  the Windows 11 SDK (10.0.26100)
- CMake 3.28 or newer
- Git

## Building

Fetch and build the OBS SDK once (about 10 minutes; it downloads roughly
1 GB into `.deps`):

```
powershell -ExecutionPolicy Bypass -File scripts\setup-obs-sdk.ps1
```

This builds only `libobs` and `obs-frontend-api` from the OBS release
pinned in `buildspec.json`, together with the prebuilt dependencies and Qt6
that the release uses. Rerunning it does nothing once it's up to date.

Then build the plugin and run the tests:

```
cmake --preset windows-x64
cmake --build --preset windows-x64
ctest --test-dir build_x64 -C RelWithDebInfo
```

The core library and its tests build without OBS:
`cmake --preset core-only`, `cmake --build --preset core-only`,
`ctest --test-dir build_core -C Debug`. The `ci-core` preset builds the
same with warnings as errors (`cmake --preset ci-core`,
`cmake --build --preset ci-core`, `ctest --preset ci-core`).

MIDI input (`PM_BUILD_MIDI`, on by default) fetches
[libremidi](https://github.com/celtera/libremidi), pinned by commit, at
configure time; it needs no OBS or Qt, so the core presets build it and
`midi-probe` too, on Windows, macOS and Linux (ALSA headers optional).

The plugin build also fetches [Ableton Link](https://github.com/Ableton/link)
(header-only, pinned by commit, with its asio submodule) and builds
`link-probe`, which joins the Link session and prints what the plugin sees.

## Running it

Install into an OBS that matches `buildspec.json` (or is newer). To test
against your installed OBS, configure with the release layout and install
into its plugin folder from an administrator prompt:

```
cmake --preset windows-x64 -DPM_PACKAGE_LAYOUT=ON
cmake --build --preset windows-x64
cmake --install build_x64 --config RelWithDebInfo --prefix C:\ProgramData\obs-studio\plugins\obs-projection-mapping
```

### Against an OBS source build

To debug into OBS itself, build OBS from source (see the OBS wiki "Build
Instructions For Windows") at the tag in `buildspec.json`, then install its
SDK into the build tree:

```
cmake --install <obs>/build_x64 --config RelWithDebInfo --component Development --prefix <obs>/build_x64/sdk
```

With CMake 4.x the OBS dependency step can fail with "Can't restore time"
while extracting the Qt6 or CEF zips. Verify the zip against the hash in
the OBS `CMakePresets.json`, extract it with `tar -xmf <zip> -C <dest>`, and
write that hash to `.deps/.dependency_<name>_x64.sha256`.

Then point the build at the checkout with `OBS_SOURCE_DIR` (it takes
precedence over `.deps`) and install into the OBS rundir:

```
set OBS_SOURCE_DIR=D:\Repositories\obs-studio
cmake --preset windows-x64
cmake --build --preset windows-x64
cmake --install build_x64 --config RelWithDebInfo --prefix %OBS_SOURCE_DIR%\build_x64\rundir\RelWithDebInfo
```

Run the development OBS with `obs64.exe --portable` from
`rundir\RelWithDebInfo\bin\64bit` to keep its config separate from an
installed OBS.

## Continuous integration

`.github/workflows/build.yml` runs on every pull request and every push to
`main`. A quick job builds and tests the core with the `ci-core` preset on
Windows and Linux. The main job builds the OBS SDK (cached until
`buildspec.json` or the setup script changes), builds the plugin with
warnings as errors, runs all the tests, and builds the installer, and uploads the release zip and installer as
workflow artifacts, so any PR build can be downloaded and tried.

## Releasing

1. Bump `VERSION` in the `project()` call in `CMakeLists.txt` and merge it
   to `main`.
2. Tag that commit and push the tag:

   ```
   git tag v0.2.0
   git push origin v0.2.0
   ```

The workflow checks that the tag matches the CMake version, builds, and
publishes a GitHub release with the Windows installer and zip, the macOS
`.pkg` and zip, a debug symbols zip, and notes generated from the merged
pull requests. A tag with a suffix, such as `v0.2.0-beta.1`, is published
as a prerelease. Code signing and notarization are optional and driven by
repository secrets: see [docs/maintainers/releasing.md](docs/maintainers/releasing.md).

## Building the installers

CI builds them on every pull request (unsigned) and uploads them as workflow artifacts.

- **Windows:** install [Inno Setup 6](https://jrsoftware.org/isinfo.php), install the plugin with
  `cmake --install build_x64 --config RelWithDebInfo --prefix release/obs-projection-mapping` (configure with
  `-DPM_PACKAGE_LAYOUT=ON`), then
  `iscc /DAppVersion=0.1.0 /DPluginDir=%CD%\release\obs-projection-mapping installer\windows\obs-projection-mapping.iss`.
  Add `/DShaderFilterDir=<folder>` (with `bin\64bit` and `data`) to include the optional obs-shaderfilter component.
- **macOS:** `installer/macos/build-pkg.sh <version> <installed obs-projection-mapping.plugin> out.pkg`.

## Updating OBS

Set `version` in `buildspec.json` to the new OBS tag and `commit` to the
commit it points at: the `refs/tags/<version>^{}` line of
`git ls-remote https://github.com/obsproject/obs-studio.git "refs/tags/<version>*"`.
The setup script refuses a tag that doesn't match the commit, and reads
the matching dependency versions and hashes from that release.
