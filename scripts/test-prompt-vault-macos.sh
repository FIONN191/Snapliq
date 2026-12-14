#!/bin/zsh
set -euo pipefail
cd "$(dirname "$0")/.."
DIR="$PWD/.build/vault-tests"
APP="$DIR/PromptVaultTests.app"
mkdir -p "$APP/Contents/MacOS" "$DIR/ModuleCache"
cat > "$APP/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>com.snapliq.tests.vault</string>
<key>CFBundleExecutable</key><string>PromptVaultTests</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>LSUIElement</key><true/>
</dict></plist>
PLIST
clang++ -mmacosx-version-min=14.0 -std=c++20 -O2 -I core/include -c core/src/geometry.cpp -o "$DIR/geometry.o"
swiftc -swift-version 5 -Onone -target arm64-apple-macosx14.0 -module-cache-path "$DIR/ModuleCache" \
 -import-objc-header core/include/snapliq_core.h apps/macos/{Support,MaterialSurface,CaptureBackend,RecordingRegion,TextAndSharing,PromptVault}.swift \
 tests/macos/PromptVaultTests.swift "$DIR/geometry.o" -lc++ \
 -framework AppKit -framework ScreenCaptureKit -framework Carbon -framework ImageIO -framework ServiceManagement -framework Vision \
 -o "$APP/Contents/MacOS/PromptVaultTests"
"$APP/Contents/MacOS/PromptVaultTests" "$DIR" "$@"
