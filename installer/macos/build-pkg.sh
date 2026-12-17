#!/usr/bin/env bash
# Builds the macOS installer (.pkg) from an installed plugin bundle.
#
#   installer/macos/build-pkg.sh <version> <path to obs-projection-mapping.plugin> <output.pkg>
#
# Without any signing variables it makes an unsigned package (a dry run: CI
# does this for pull requests). With them it signs, notarizes and staples:
#
#   APPLE_APPLICATION_IDENTITY  "Developer ID Application: Name (TEAMID)"; signs the bundle
#                               with the hardened runtime (needed for notarization)
#   APPLE_INSTALLER_IDENTITY    "Developer ID Installer: Name (TEAMID)"; signs the .pkg
#   APPLE_ID, APPLE_TEAM_ID, APPLE_APP_PASSWORD
#                               an app-specific password, for `notarytool` (notarizes
#                               when all three and APPLE_INSTALLER_IDENTITY are set)
#
# The certificates must already be in a keychain the runner can use (see
# docs/maintainers/releasing.md).
set -euo pipefail

version=${1:?version}
bundle=${2:?plugin bundle}
output=${3:?output pkg}
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/root" "$work/resources"
ditto "$bundle" "$work/root/obs-projection-mapping.plugin"

if [[ -n ${APPLE_APPLICATION_IDENTITY:-} ]]; then
  echo "Signing the plugin with $APPLE_APPLICATION_IDENTITY"
  codesign --force --deep --options runtime --timestamp \
    --sign "$APPLE_APPLICATION_IDENTITY" "$work/root/obs-projection-mapping.plugin"
  codesign --verify --strict --verbose=2 "$work/root/obs-projection-mapping.plugin"
else
  echo "No APPLE_APPLICATION_IDENTITY: the plugin keeps its ad-hoc signature (dry run)"
fi

# The bundle must install where the installer says, not wherever another
# copy happens to be, and a newer one replaces an older one.
component_plist=()
pkgbuild --analyze --root "$work/root" "$work/components.plist" >/dev/null
# `--analyze` lists the bundles it finds; without one there is nothing to edit
# (and pkgbuild then installs the folder as is).
if /usr/libexec/PlistBuddy -c "Print :0:RootRelativeBundlePath" "$work/components.plist" >/dev/null 2>&1; then
  /usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" "$work/components.plist"
  /usr/libexec/PlistBuddy -c "Set :0:BundleOverwriteAction upgrade" "$work/components.plist" || true
  component_plist=(--component-plist "$work/components.plist")
else
  echo "pkgbuild --analyze found no bundle in the root; building without a component plist"
fi

pkgbuild --root "$work/root" \
  ${component_plist[@]+"${component_plist[@]}"} \
  --identifier com.pkmnct.obs-projection-mapping.pkg \
  --version "$version" \
  --install-location "/Library/Application Support/obs-studio/plugins" \
  "$work/plugin.pkg"

sed "s/@VERSION@/$version/g" "$here/distribution.xml" >"$work/distribution.xml"
cp "$here"/resources/*.html "$work/resources/"
cp "$repo/LICENSE" "$work/resources/LICENSE"

sign_args=()
if [[ -n ${APPLE_INSTALLER_IDENTITY:-} ]]; then
  sign_args=(--sign "$APPLE_INSTALLER_IDENTITY" --timestamp)
else
  echo "No APPLE_INSTALLER_IDENTITY: the .pkg is unsigned (dry run)"
fi
mkdir -p "$(dirname "$output")"
productbuild --distribution "$work/distribution.xml" \
  --resources "$work/resources" --package-path "$work" \
  --version "$version" "${sign_args[@]}" "$output"

if [[ -n ${APPLE_INSTALLER_IDENTITY:-} && -n ${APPLE_ID:-} && -n ${APPLE_TEAM_ID:-} && -n ${APPLE_APP_PASSWORD:-} ]]; then
  echo "Notarizing (this waits for Apple, usually a few minutes)"
  xcrun notarytool submit "$output" --apple-id "$APPLE_ID" --team-id "$APPLE_TEAM_ID" \
    --password "$APPLE_APP_PASSWORD" --wait
  xcrun stapler staple "$output"
  xcrun stapler validate "$output"
else
  echo "Not notarized: Gatekeeper will make people right-click > Open (see docs/install.md)"
fi
echo "Built $output"
