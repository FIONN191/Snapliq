#!/bin/zsh
set -euo pipefail
cd "$(dirname "$0")/.."
DIR=.build/screenshot-tests
APP="$DIR/ScreenshotWorkflowTests.app"
mkdir -p "$APP/Contents/MacOS" "$DIR/ModuleCache"
cat > "$APP/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>com.snapliq.tests.screenshot</string>
<key>CFBundleExecutable</key><string>ScreenshotWorkflowTests</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>LSUIElement</key><true/>
</dict></plist>
PLIST
for name in geometry screenshot_title; do
 clang++ -mmacosx-version-min=14.0 -std=c++20 -O2 -I core/include -c core/src/$name.cpp -o "$DIR/$name.o"
done
swiftc -swift-version 5 -Onone -target arm64-apple-macosx14.0 -module-cache-path "$DIR/ModuleCache" \
 -import-objc-header core/include/snapliq_core.h apps/macos/{Support,MaterialSurface,CaptureBackend,RecordingRegion,SmartSelection,TextAndSharing,PromptVault,ScreenshotNaming,Orb,Selection}.swift \
 tests/macos/ScreenshotWorkflowTests.swift "$DIR/geometry.o" "$DIR/screenshot_title.o" \
 -lc++ -framework AppKit -framework ScreenCaptureKit -framework Carbon -framework ImageIO -framework ServiceManagement -framework Vision \
 -o "$APP/Contents/MacOS/ScreenshotWorkflowTests"
"$APP/Contents/MacOS/ScreenshotWorkflowTests" "$PWD/$DIR" "$@"
