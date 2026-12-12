import AppKit
#if SNAPLIQ_SPARKLE
import Sparkle
#endif

struct UpdateRelease: Decodable {
    let tag_name: String
    let draft: Bool
    let prerelease: Bool
    let assets: [Asset]
    struct Asset: Decodable { let name: String }

    static let repository = "FIONN191/Snapliq"
    static let endpoint = URL(string: "https://api.github.com/repos/\(repository)/releases/latest")!
    static func versionParts(_ text: String) -> [Int]? {
        let parts = text.split(separator: ".", omittingEmptySubsequences: false)
        guard parts.count == 3 else { return nil }
        let numbers = parts.compactMap { part -> Int? in
            guard !part.isEmpty, part.utf8.allSatisfy({ (48...57).contains($0) }) else { return nil }
            return Int(part)
        }
        return numbers.count == 3 ? numbers : nil
    }
    var version: String? {
        guard tag_name.hasPrefix("v"), Self.versionParts(String(tag_name.dropFirst())) != nil else { return nil }
        return String(tag_name.dropFirst())
    }
    func downloadURL(newerThan installed: String) -> URL? {
        guard !draft, !prerelease, let version,
              let current = Self.versionParts(installed), let next = Self.versionParts(version),
              current.lexicographicallyPrecedes(next), assets.contains(where: { $0.name == "Snapliq-macOS.dmg" }) else { return nil }
        return URL(string: "https://github.com/\(Self.repository)/releases/download/\(tag_name)/Snapliq-macOS.dmg")
    }

    func shouldRemind(using defaults: UserDefaults, now: Date = Date()) -> Bool {
        guard let version, defaults.string(forKey: "updatesSkippedVersion") != version else { return false }
        return defaults.string(forKey: "updatesDeferredVersion") != version ||
            now.timeIntervalSince1970 >= defaults.double(forKey: "updatesDeferredUntil")
    }
}

final class SoftwareUpdates: NSObject {
    private let defaults = UserDefaults.standard
    private var timer: Timer?
    private var checking = false
    private var presenting = false
    private var pending: (release: UpdateRelease, manual: Bool)?
    var canInterrupt: () -> Bool = { true }

    #if SNAPLIQ_SPARKLE
    private lazy var sparkle = SPUStandardUpdaterController(startingUpdater: false, updaterDelegate: self, userDriverDelegate: nil)
    #endif

    func start() {
        #if SNAPLIQ_SPARKLE
        sparkle.startUpdater()
        #else
        timer = Timer.scheduledTimer(withTimeInterval: 60, repeats: true) { [weak self] _ in self?.backgroundTick() }
        DispatchQueue.main.asyncAfter(deadline: .now() + 20) { [weak self] in self?.backgroundTick() }
        #endif
    }

    deinit { timer?.invalidate() }

    private func backgroundTick() {
        guard canInterrupt(), !presenting else { return }
        if let next = pending {
            pending = nil
            offer(next.release, manual: next.manual)
        } else if automaticallyChecks, Date().timeIntervalSince1970 - defaults.double(forKey: "updatesLastAttempt") >= 6 * 60 * 60 {
            check(manual: false)
        }
    }

    private var automaticallyChecks: Bool {
        #if SNAPLIQ_SPARKLE
        sparkle.updater.automaticallyChecksForUpdates
        #else
        defaults.object(forKey: "updatesAutomaticallyCheck") as? Bool ?? true
        #endif
    }

    func showSettings() {
        guard canInterrupt(), !presenting else { return }
        presenting = true
        let panel = NSAlert()
        panel.messageText = L("软件更新", "Software Update")
        panel.informativeText = L("当前版本 \(Product.version)", "Current version \(Product.version)")
        let checkToggle = NSButton(checkboxWithTitle: L("自动检查新版本", "Automatically check for updates"), target: nil, action: nil)
        checkToggle.state = automaticallyChecks ? .on : .off
        let autoToggle = NSButton(checkboxWithTitle: L("自动下载并安装更新", "Automatically download and install updates"), target: nil, action: nil)
        #if SNAPLIQ_SPARKLE
        autoToggle.state = sparkle.updater.automaticallyDownloadsUpdates ? .on : .off
        let controls: [NSView] = [checkToggle, autoToggle]
        #else
        autoToggle.isEnabled = false
        let hint = NSTextField(labelWithString: L("开发版可提示并下载新版本。自动安装需要签名发行版。", "Development builds can notify you and open downloads. Auto-install requires a signed release."))
        hint.lineBreakMode = .byWordWrapping
        hint.maximumNumberOfLines = 0
        hint.preferredMaxLayoutWidth = 320
        hint.widthAnchor.constraint(equalToConstant: 320).isActive = true
        hint.textColor = .secondaryLabelColor
        let controls: [NSView] = [checkToggle, autoToggle, hint]
        #endif
        let stack = NSStackView(views: controls)
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 8
        stack.frame.size = stack.fittingSize
        panel.accessoryView = stack
        panel.addButton(withTitle: L("完成", "Done"))
        panel.addButton(withTitle: L("立即检查", "Check Now"))
        NSApp.activate(ignoringOtherApps: true)
        let result = panel.runModal()
        presenting = false
        #if SNAPLIQ_SPARKLE
        sparkle.updater.automaticallyChecksForUpdates = checkToggle.state == .on
        sparkle.updater.automaticallyDownloadsUpdates = checkToggle.state == .on && autoToggle.state == .on
        #else
        defaults.set(checkToggle.state == .on, forKey: "updatesAutomaticallyCheck")
        #endif
        if result == .alertSecondButtonReturn { check() }
    }

    func check(manual: Bool = true) {
        guard !checking, !presenting, canInterrupt() else { return }
        #if SNAPLIQ_SPARKLE
        if manual { sparkle.checkForUpdates(nil) }
        #else
        checking = true
        defaults.set(Date().timeIntervalSince1970, forKey: "updatesLastAttempt")
        var request = URLRequest(url: UpdateRelease.endpoint, timeoutInterval: 15)
        request.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
        URLSession.shared.dataTask(with: request) { [weak self] data, response, _ in
            let release: UpdateRelease?
            if let data, data.count <= 1_000_000, (response as? HTTPURLResponse)?.statusCode == 200 {
                release = try? JSONDecoder().decode(UpdateRelease.self, from: data)
            } else {
                release = nil
            }
            DispatchQueue.main.async {
                guard let self else { return }
                self.checking = false
                if let release { self.offer(release, manual: manual) }
                else if manual, self.canInterrupt(), !self.presenting {
                    showError(L("无法检查更新，请稍后重试。", "Couldn't check for updates. Try again later."))
                }
            }
        }.resume()
        #endif
    }

    private func offer(_ release: UpdateRelease, manual: Bool) {
        guard let url = release.downloadURL(newerThan: Product.version), let version = release.version else {
            if manual, canInterrupt(), !presenting { showError(L("当前没有可用的新版本。", "No newer version is available.")) }
            return
        }
        guard manual || (automaticallyChecks && release.shouldRemind(using: defaults)) else { return }
        guard canInterrupt(), !presenting else { pending = (release, manual); return }
        presenting = true
        defer { presenting = false }
        let panel = NSAlert()
        panel.messageText = L("Snapliq \(version) 已发布", "Snapliq \(version) is available")
        panel.informativeText = L("当前版本 \(Product.version)。可下载新版安装包，或稍后再提醒。", "You have \(Product.version). Download the installer now or get a reminder later.")
        panel.addButton(withTitle: L("下载更新", "Download Update"))
        panel.addButton(withTitle: L("稍后提醒", "Remind Me Later"))
        panel.addButton(withTitle: L("跳过此版本", "Skip This Version"))
        NSApp.activate(ignoringOtherApps: true)
        switch panel.runModal() {
        case .alertFirstButtonReturn: NSWorkspace.shared.open(url)
        case .alertThirdButtonReturn: defaults.set(version, forKey: "updatesSkippedVersion")
        default:
            defaults.set(version, forKey: "updatesDeferredVersion")
            defaults.set(Date().addingTimeInterval(24 * 60 * 60).timeIntervalSince1970, forKey: "updatesDeferredUntil")
        }
    }
}

#if SNAPLIQ_SPARKLE
extension SoftwareUpdates: SPUUpdaterDelegate {
    func updater(_ updater: SPUUpdater, mayPerform updateCheck: SPUUpdateCheck) throws {
        guard canInterrupt(), !presenting else {
            throw NSError(domain: "Snapliq.SoftwareUpdates", code: 1, userInfo: [
                NSLocalizedDescriptionKey: L("请先完成当前截图或录屏。", "Finish the current capture or recording first.")
            ])
        }
    }

    func updater(_ updater: SPUUpdater, shouldPostponeRelaunchForUpdate item: SUAppcastItem, untilInvokingBlock installHandler: @escaping () -> Void) -> Bool {
        guard !canInterrupt() || presenting else { return false }
        resumeWhenIdle(installHandler)
        return true
    }

    private func resumeWhenIdle(_ install: @escaping () -> Void) {
        DispatchQueue.main.asyncAfter(deadline: .now() + 2) { [weak self] in
            guard let self else { return }
            if self.canInterrupt(), !self.presenting { install() }
            else { self.resumeWhenIdle(install) }
        }
    }
}
#endif
