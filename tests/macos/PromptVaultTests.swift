import AppKit

@main struct PromptVaultTests {
    static func check(_ value: Bool, _ message: String) {
        if !value { fputs("FAIL \(message)\n", stderr); exit(1) }
    }
    @MainActor static func wait(_ condition: () -> Bool) async throws {
        for _ in 0..<300 {
            if condition() { return }
            try await Task.sleep(nanoseconds: 50_000_000)
        }
        check(false, "Timed out waiting for OCR action")
    }

    @MainActor static func main() async throws {
        let app = NSApplication.shared
        app.setActivationPolicy(.prohibited)
        check(Bundle.main.bundleIdentifier == "com.snapliq.tests.vault", "Require an isolated test application")
        let output = URL(fileURLWithPath: CommandLine.arguments[1], isDirectory: true)
        let marker = CommandLine.arguments.count == 4 ? URL(fileURLWithPath: CommandLine.arguments[2]) : nil
        let peer = marker == nil ? nil : Int32(CommandLine.arguments[3])
        if let marker {
            check(marker.lastPathComponent == "snapliq-quick-v1" && marker.deletingLastPathComponent().lastPathComponent.hasPrefix("pvp-snapliq-test-") &&
                  marker.resolvingSymlinksInPath() != PromptVault.marker.resolvingSymlinksInPath() && (peer ?? 0) > 0,
                  "Only use an isolated Prompt Vault test profile")
        }
        let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 1000, pixelsHigh: 200, bitsPerSample: 8,
            samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: bitmap)
        NSColor.white.setFill()
        NSRect(x: 0, y: 0, width: 1000, height: 200).fill()
        ("Capture 123" as NSString).draw(at: .init(x: 45, y: 80), withAttributes: [
            .font: NSFont.systemFont(ofSize: 70), .foregroundColor: NSColor.black])
        NSGraphicsContext.restoreGraphicsState()
        let image = bitmap.cgImage!
        var submissions = [String]()
        var outcome: PromptVault.Outcome = .saved
        let panel = OCRPanel(image: image, savePrompt: { body in
            submissions.append(body)
            try? await Task.sleep(nanoseconds: 90_000_000)
            if let marker, let peer, submissions.count <= 2 {
                let result = await Task.detached {
                    PromptVault.exchange(Data(body.utf8), marker: marker, expectedPID: peer)
                }.value
                check(result == (submissions.count == 1 ? .saved : .duplicate), "Wrong receiver response \(String(describing: result))")
                return result ?? .failed
            }
            return outcome
        }, present: false)
        let window = panel.window!
        let root = window.contentView!
        func descendants(_ view: NSView) -> [NSView] { [view] + view.subviews.flatMap(descendants) }
        let controls = descendants(root)
        func control(_ id: String) -> NSView { controls.first { $0.accessibilityIdentifier() == "snapliq.ocr." + id }! }
        let save = control("savePrompt") as! NSButton
        let copy = control("copy") as! NSButton
        let text = control("text") as! NSTextView
        let status = control("status") as! NSTextField
        func edit(_ value: String) {
            text.string = value
            text.didChangeText()
        }
        check(!save.isEnabled && !copy.isEnabled, "Recognition pending")
        try await wait { text.isEditable }
        check(text.string.contains("123") && save.isEnabled && copy.isEnabled, "Generated-image OCR result")
        edit(" \t\n")
        check(!save.isEnabled && !copy.isEnabled, "Blank text")
        let sample = "微缩森林里的晨光，露珠挂在蕨叶上。\n柔和的侧逆光，浅景深，保留苔藓的细节。\n\nMacro photography · 85 mm"
        edit(sample)
        text.setSelectedRange(NSRange(location: 2, length: 3))
        for lang in [AppLanguage.english, .chinese] {
            Localization.shared.language = lang
            check(save.title == (lang == .english ? "Save to Prompt Vault Pro" : "保存至 Prompt Vault Pro"), "Save localization")
            for width in [360, 600, 920] {
                window.setContentSize(NSSize(width: width, height: 285))
                panel.windowDidResize(Notification(name: NSWindow.didResizeNotification, object: window))
                root.layoutSubtreeIfNeeded()
                func box(_ v: NSView) -> NSRect { v.convert(v.bounds, to: root) }
                for b in [save, copy] {
                    check(root.bounds.contains(box(b)) && abs(b.alignmentRect(forFrame: b.frame).width - b.intrinsicContentSize.width) <= 1, "Button clipped at \(width)")
                }
                check(box(save).maxX <= box(copy).minX && !box(status).intersects(box(save)) && !box(status).intersects(box(copy)), "Status overlaps actions at \(width)")
                for appearance in [NSAppearance.Name.aqua, .darkAqua] {
                    window.appearance = NSAppearance(named: appearance)
                    root.layoutSubtreeIfNeeded()
                    check(root.bounds.contains(box(status)) && box(status).maxY < box(text.enclosingScrollView!).minY,
                          "Status overlaps the editor in \(appearance)")
                }
            }
        }
        check(text.string == sample && text.selectedRange() == NSRange(location: 2, length: 3), "Did not preserve edit or selection")
        save.performClick(nil)
        check(!save.isEnabled && copy.isEnabled, "Save in flight")
        save.performClick(nil)
        try await wait { status.stringValue == "已存入「快速提示词」" }
        check(submissions == [sample] && !save.isEnabled && text.string == sample, "Single submission, edited text intact")
        // CRLF from a Windows edit control is the same prompt in the library.
        outcome = .duplicate
        edit(sample.replacingOccurrences(of: "\n", with: "\r\n"))
        save.performClick(nil)
        try await wait { status.stringValue == "「快速提示词」中已存在" }
        check(submissions.count == 2 && !save.isEnabled, "Duplicate outcome")
        edit("User draft")
        outcome = .failed
        save.performClick(nil)
        try await wait { save.isEnabled }
        check(text.string == "User draft" && status.stringValue.contains("失败"), "Save error and retry")
        outcome = .saved
        save.performClick(nil)
        edit("A different draft")
        try await wait { save.isEnabled }
        check(text.string == "A different draft" && !status.stringValue.contains("已存入"), "Late response changed a new draft")
        save.performClick(nil)
        window.close()
        try await Task.sleep(nanoseconds: 150_000_000)
        check(!window.isVisible, "Closed window reappeared")
        check(PromptVault.exchange(Data([1]), marker: output.appendingPathComponent("absent"), expectedPID: getpid()) == nil, "Absent receiver")
        check(PromptVault.exchange(Data(count: 1_048_577), marker: output, expectedPID: 0) == .tooLong, "Size guard")
        print("PASS OCR, edited full text, bilingual layouts at 360/600/920 pt, dark/light, blank and pending disable, duplicate, retry, edit/close during save" + (peer != nil ? ", live receiver" : ""))
    }
}
