#!/bin/zsh
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p .build/macos outputs
clang++ -mmacosx-version-min=14.0 -std=c++20 -O2 -I core/include -c core/src/geometry.cpp -o .build/macos/geometry.o
clang++ -mmacosx-version-min=14.0 -std=c++20 -O2 -I core/include -c core/src/screenshot_title.cpp -o .build/macos/title.o
clang++ -mmacosx-version-min=14.0 -std=c++20 -O2 -I core/include tests/core_tests.cpp .build/macos/geometry.o -o .build/macos/core_tests
.build/macos/core_tests
VERSION="$(python3 -c 'import json; print(json.load(open("brand/product.json"))["version"])')"
APP="${SNAPLIQ_APP_PATH:-outputs/builds/$VERSION/Snapliq.app}"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
GLASS_FLAGS=()
UPDATE_FLAGS=()
SIGN_FLAGS=()
SDK_MAJOR="$(xcrun --show-sdk-version | cut -d. -f1)"
if (( SDK_MAJOR >= 26 )); then GLASS_FLAGS=(-D SNAPLIQ_GLASS); fi
if [[ -n "${SNAPLIQ_SPARKLE_DIST:-}${SNAPLIQ_UPDATE_FEED_URL:-}${SNAPLIQ_UPDATE_PUBLIC_KEY:-}" ]]; then
  : "${SNAPLIQ_SPARKLE_DIST:?Path to the verified Sparkle distribution is required}"
  : "${SNAPLIQ_UPDATE_FEED_URL:?HTTPS appcast URL is required}"
  : "${SNAPLIQ_UPDATE_PUBLIC_KEY:?Sparkle Ed25519 public key is required}"
  [[ "${SNAPLIQ_SIGNING_IDENTITY:-}" == 'Developer ID Application: '* ]] || { print -u2 'Automatic-update builds require a Developer ID Application identity.'; exit 2; }
  [[ -n "${SNAPLIQ_APP_PATH:-}" ]] || { print -u2 'Set SNAPLIQ_APP_PATH to a separate output bundle for signed update builds.'; exit 2; }
  SPARKLE_VERSION=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$SNAPLIQ_SPARKLE_DIST/Sparkle.framework/Resources/Info.plist")
  [[ "$SPARKLE_VERSION" == 2.10.1 ]] || { print -u2 'Use the supported Sparkle 2.10.1 distribution.'; exit 2; }
  UPDATE_FLAGS=(-D SNAPLIQ_SPARKLE -F "$SNAPLIQ_SPARKLE_DIST" -framework Sparkle -Xlinker -rpath -Xlinker @executable_path/../Frameworks)
  SIGN_FLAGS=(--options runtime --timestamp)
  FRAMEWORK="$APP/Contents/Frameworks/Sparkle.framework"
  mkdir -p "$APP/Contents/Frameworks"
  ditto "$SNAPLIQ_SPARKLE_DIST/Sparkle.framework" "$FRAMEWORK"
  for component in Autoupdate Updater.app XPCServices/Downloader.xpc XPCServices/Installer.xpc; do
    codesign --force "${SIGN_FLAGS[@]}" --sign "$SNAPLIQ_SIGNING_IDENTITY" "$FRAMEWORK/Versions/Current/$component"
  done
  codesign --force "${SIGN_FLAGS[@]}" --sign "$SNAPLIQ_SIGNING_IDENTITY" "$FRAMEWORK"
fi
swiftc -swift-version 5 -O -target arm64-apple-macosx14.0 -module-cache-path .build/macos/ModuleCache \
  -import-objc-header core/include/snapliq_core.h apps/macos/*.swift .build/macos/geometry.o .build/macos/title.o -lc++ \
  -framework AppKit -framework ScreenCaptureKit -framework Carbon -framework ImageIO -framework ServiceManagement -framework Vision -framework AVFoundation -framework CoreMedia -framework CoreAudio \
  "${GLASS_FLAGS[@]}" "${UPDATE_FLAGS[@]}" -o "$APP/Contents/MacOS/Snapliq"
swiftc -swift-version 5 -O -target arm64-apple-macosx14.0 -module-cache-path .build/macos/ModuleCache apps/bridge-macos/main.swift -framework AppKit -o "$APP/Contents/MacOS/SnapliqBridge"
codesign --force "${SIGN_FLAGS[@]}" --sign "${SNAPLIQ_SIGNING_IDENTITY:--}" --identifier com.snapliq.bridge.development "$APP/Contents/MacOS/SnapliqBridge"
python3 scripts/bundle-metadata.py "$APP"
if [[ -f assets/generated/Snapliq.icns ]]; then cp assets/generated/Snapliq.icns "$APP/Contents/Resources/AppIcon.icns"; fi
codesign --force "${SIGN_FLAGS[@]}" --sign "${SNAPLIQ_SIGNING_IDENTITY:--}" --identifier com.snapliq.desktop.development "$APP"
codesign --verify --deep --strict "$APP"
echo "Built standalone arm64 development app: $APP"
