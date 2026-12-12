#!/bin/zsh
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p .build/macos
swiftc -swift-version 5 -Onone -target arm64-apple-macosx14.0 -module-cache-path .build/macos/ModuleCache \
 -import-objc-header core/include/snapliq_core.h apps/macos/Support.swift apps/macos/MaterialSurface.swift apps/macos/SoftwareUpdates.swift \
 tests/macos/SoftwareUpdateTests.swift -framework AppKit -framework ScreenCaptureKit -framework Carbon -framework ServiceManagement \
 -o .build/macos/software_update_tests
.build/macos/software_update_tests "$@"
