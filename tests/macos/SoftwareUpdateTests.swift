import Foundation

@main struct SoftwareUpdateTests {
    static func main() throws {
        func release(_ tag: String, draft: Bool = false, prerelease: Bool = false, asset: String = "Snapliq-macOS.dmg") -> UpdateRelease {
            UpdateRelease(tag_name: tag, draft: draft, prerelease: prerelease, assets: [.init(name: asset)])
        }
        let current = "0.2.9"
        let update = release("v0.2.10")
        precondition(update.downloadURL(newerThan: current)?.absoluteString ==
                     "https://github.com/FIONN191/Snapliq/releases/download/v0.2.10/Snapliq-macOS.dmg")
        for invalid in [release("v0.2.9"), release("v0.2.8"), release("v0.2.10-beta"), release("v0.2.10", draft: true),
                        release("v0.2.10", prerelease: true), release("v0.2.10", asset: "Snapliq-Windows-Setup.exe"), release("v0.2.10/other")] {
            precondition(invalid.downloadURL(newerThan: current) == nil)
        }
        precondition(update.downloadURL(newerThan: "development") == nil)
        let domain = "com.snapliq.tests.updates." + UUID().uuidString
        let prefs = UserDefaults(suiteName: domain)!
        defer { prefs.removePersistentDomain(forName: domain) }
        prefs.set("0.2.10", forKey: "updatesSkippedVersion")
        precondition(!update.shouldRemind(using: prefs) && release("v0.2.11").shouldRemind(using: prefs))
        precondition(update.downloadURL(newerThan: current) != nil, "Skipping should not prevent a manual check")
        prefs.removeObject(forKey: "updatesSkippedVersion")
        prefs.set("0.2.10", forKey: "updatesDeferredVersion")
        prefs.set(3600.0, forKey: "updatesDeferredUntil")
        precondition(!update.shouldRemind(using: prefs, now: Date(timeIntervalSince1970: 3599)))
        precondition(update.shouldRemind(using: prefs, now: Date(timeIntervalSince1970: 3600)))
        precondition(release("v0.2.11").shouldRemind(using: prefs, now: Date(timeIntervalSince1970: 3599)))
        if let response = CommandLine.arguments.dropFirst().first {
            let latest = try JSONDecoder().decode(UpdateRelease.self, from: Data(contentsOf: URL(fileURLWithPath: response)))
            precondition(latest.version != nil && latest.downloadURL(newerThan: "0.0.0") != nil)
            print("PASS live GitHub release metadata: \(latest.tag_name)")
        }
        print("PASS update comparison, platform asset selection, and stable release filtering")
    }
}
