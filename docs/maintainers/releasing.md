# Releasing, installers and code signing

## What a release contains

Tagging `vX.Y.Z` (the tag must match `VERSION` in `CMakeLists.txt`) makes the *Build* workflow publish:

| File | From |
| --- | --- |
| `obs-projection-mapping-X.Y.Z-windows-x64-setup.exe` | Inno Setup, `installer/windows/obs-projection-mapping.iss`; bundles obs-shaderfilter as an optional component |
| `obs-projection-mapping-X.Y.Z-windows-x64.zip` and `-pdb.zip` | manual install, debug symbols |
| `obs-projection-mapping-X.Y.Z-macos-arm64.pkg` | `installer/macos/build-pkg.sh` |
| `obs-projection-mapping-X.Y.Z-macos-arm64.zip` | manual install |

Every pull request builds the same files unsigned and uploads them as workflow artifacts, so an installer can be tried before
merge. Only tags publish a release.

## Windows

- Plugin goes to `%ProgramData%\obs-studio\plugins\obs-projection-mapping\{bin\64bit,data}`; for a portable OBS the
  installer uses the OBS folder (`obs-plugins\64bit`, `data\obs-plugins\...`), because a portable OBS does not read ProgramData.
- obs-shaderfilter is downloaded in CI at a pinned version and SHA-256 (`Fetch obs-shaderfilter` step) and bundled. To update
  it, change both values. Its licence is GPL-2.0, same family as this plugin.
- **Signing (not yet set up).** Unsigned installers show SmartScreen's "Windows protected your PC". To sign, add repository secrets
  `WINDOWS_SIGN_PFX_BASE64` (a base64 Authenticode `.pfx`) and `WINDOWS_SIGN_PFX_PASSWORD`; CI then signs the DLL and the
  installer (`installer/windows/sign.ps1`). An EV certificate removes SmartScreen warnings at once; an OV certificate builds
  reputation over time. Azure Trusted Signing is an alternative: replace `sign.ps1`.

## macOS

- OBS on Apple Silicon reads only `~/Library/Application Support/obs-studio/plugins`, so the `.pkg` installs for the current user
  (`enable_currentUserHome`). Command line: `installer -pkg X.pkg -target CurrentUserHomeDirectory`.
- obs-shaderfilter is only linked from the installer's last page (its own `.pkg`); a package cannot nest another product archive.
- **Signing and notarization (not yet set up).** Needs a paid Apple Developer Program membership and two certificates:
  *Developer ID Application* (signs the plugin) and *Developer ID Installer* (signs the `.pkg`). Export both into one `.p12`.
  Repository secrets used by CI:

  | Secret | Value |
  | --- | --- |
  | `APPLE_CERTIFICATES_P12_BASE64`, `APPLE_CERTIFICATES_PASSWORD` | the `.p12`, base64, and its password |
  | `KEYCHAIN_PASSWORD` | any random string (temporary CI keychain) |
  | `APPLE_APPLICATION_IDENTITY` | e.g. `Developer ID Application: Name (TEAMID)` |
  | `APPLE_INSTALLER_IDENTITY` | e.g. `Developer ID Installer: Name (TEAMID)` |
  | `APPLE_ID`, `APPLE_TEAM_ID`, `APPLE_APP_PASSWORD` | notarization login (an app-specific password) |

  With them, the script signs the plugin with the hardened runtime, signs the `.pkg`, notarizes it with `notarytool`, staples it.
  Without them it builds an unsigned package (users right-click > Open).
- Test locally: `installer/macos/build-pkg.sh 0.1.0 <path to obs-projection-mapping.plugin> out.pkg`.

## Checklist

1. Bump `VERSION`, merge to `main`.
2. `git tag vX.Y.Z && git push origin vX.Y.Z`.
3. Check the release page; download both installers on clean machines and run the wizard.
4. Replace placeholder images ([images/README.md](../images/README.md)) before announcing.
