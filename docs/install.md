# Install

You need **OBS Studio 32.2 or newer** (free, from [obsproject.com](https://obsproject.com)).
Windows 10 or 11 (64-bit), or macOS 13 or newer on Apple Silicon.

The easiest way is the installer. Zip files are there too, for people who like to copy files themselves.

## Windows

1. Open the [latest release](https://github.com/pkmnct/obs-projection-mapping/releases/latest) and download
   **`obs-projection-mapping-<version>-windows-x64-setup.exe`**.
2. Close OBS, then run the file. If Windows says **"Windows protected your PC"**, click **More info**, then
   **Run anyway** (this message appears for any program from a small publisher until it is code-signed).
3. When it asks **Which OBS Studio?** leave the first choice for a normal OBS. Choose *portable* only if your OBS
   lives in a folder you unzipped yourself (it has a file called `portable_mode` next to `bin`).
4. Leave **obs-shaderfilter** ticked. It adds the mixer's *Grid* and *Distort* effects. Untick it if you already have it.
5. Start OBS. The **Quick Setup** window opens by itself ([Your first show](first-show.md)).

Update by running the newer installer. Uninstall from **Settings > Apps > Installed apps**.

![The installer asking which OBS Studio to use](images/install-windows-installer.svg)

## macOS

1. Download **`obs-projection-mapping-<version>-macos-arm64.pkg`** from the latest release. Close OBS.
2. Double-click it. Choose **Install for me only** when asked where to install.
3. If macOS says it cannot verify the developer, right-click (or Control-click) the file, choose **Open**, then **Open**
   again. Or open **System Settings > Privacy & Security** and click **Open Anyway**.
4. Start OBS. The **Quick Setup** window opens by itself.
5. For the *Grid* and *Distort* effects also install
   [obs-shaderfilter](https://github.com/exeldro/obs-shaderfilter/releases/latest) (its `macos-arm64.pkg`).

OBS must be in `/Applications` (the plugin finds OBS's libraries there). Intel Macs are not supported yet.

## Installing by hand (zip)

Use the zip if you cannot run installers (a locked-down computer), or to put the plugin somewhere unusual.

**Windows.** Close OBS. Extract the `windows-x64.zip` into `C:\ProgramData\obs-studio\plugins\` (a hidden folder;
type the path into File Explorer's address bar). You must end up with
`C:\ProgramData\obs-studio\plugins\obs-projection-mapping\bin\64bit\obs-projection-mapping.dll`. Do not unpack it
one folder too deep.

*Portable OBS* ignores that folder. Copy the zip's `bin\64bit\obs-projection-mapping.dll` into your OBS's
`obs-plugins\64bit\`, and its `data` folder's contents into `data\obs-plugins\obs-projection-mapping\`.

**macOS.** Close OBS. Unzip the `macos-arm64.zip` into `~/Library/Application Support/obs-studio/plugins/` so you
have `.../plugins/obs-projection-mapping.plugin`. The plugin is not notarized, so in Terminal run:

```
xattr -dr com.apple.quarantine ~/Library/Application\ Support/obs-studio/plugins/obs-projection-mapping.plugin
```

(To open that folder: in Finder choose **Go > Go to Folder...** and paste `~/Library/Application Support/obs-studio/plugins`.)

## Did it work?

Start OBS and look at the **Tools** menu. You should see **Projection Mapping Setup Wizard...** and
**Projection Mapping Editor**. If not, see [Troubleshooting](troubleshooting.md#the-plugin-is-not-in-obs).

The `-pdb.zip` in the release is for developers.
