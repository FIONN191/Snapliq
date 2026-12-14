import AppKit
import Darwin

/// One explicit, local save. Snapliq never opens Prompt Vault's library or
/// passes prompt text to Launch Services, a shell, logs, or the clipboard.
enum PromptVault {
    enum Outcome: Equatable {
        case saved, duplicate, missing, needsUpdate, unavailable, failed, tooLong, unconfirmed
    }
    static let maximumBytes = 1_048_576
    static let identifier = "com.fionn.promptvaultpro"
    static let marker = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
        .appendingPathComponent("prompt-vault-pro/snapliq-quick-v1")

    @MainActor static func save(_ text: String) async -> Outcome {
        let body = Data(text.utf8)
        guard !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty, !text.utf8.contains(0) else { return .failed }
        guard body.count <= maximumBytes else { return .tooLong }
        let running = NSRunningApplication.runningApplications(withBundleIdentifier: identifier).first { !$0.isTerminated }
        let paths = [URL(fileURLWithPath: "/Applications/PromptVaultPro.app"),
                     FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Applications/PromptVaultPro.app")]
        guard let url = running?.bundleURL ?? paths.first(where: { Bundle(url: $0)?.bundleIdentifier == identifier }),
              let bundle = Bundle(url: url), bundle.bundleIdentifier == identifier,
              let version = bundle.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String else { return .missing }
        guard version.compare("1.0.24", options: .numeric) != .orderedAscending else { return .needsUpdate }
        let target: NSRunningApplication
        if let running {
            target = running
        } else {
            let config = NSWorkspace.OpenConfiguration()
            config.activates = false
            config.arguments = ["--startup"]
            do { target = try await NSWorkspace.shared.openApplication(at: url, configuration: config) }
            catch { return .unavailable }
        }
        guard target.bundleIdentifier == identifier, target.processIdentifier > 0 else { return .unavailable }
        let pid = target.processIdentifier
        return await Task.detached(priority: .userInitiated) {
            // Retry discovery during a cold start. Never retransmit after writing.
            for _ in 0..<80 {
                if let outcome = exchange(body, marker: marker, expectedPID: pid) { return outcome }
                guard kill(pid, 0) == 0 else { break }
                try? await Task.sleep(nanoseconds: 100_000_000)
            }
            return .unavailable
        }.value
    }

    private static func capability(at url: URL, expectedPID: pid_t) -> (path: String, key: Data)? {
        let fd = open(url.path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)
        guard fd >= 0 else { return nil }
        defer { close(fd) }
        var info = stat()
        guard fstat(fd, &info) == 0, info.st_uid == geteuid(), info.st_mode & S_IFMT == S_IFREG,
              info.st_mode & 0o077 == 0, (66...80).contains(info.st_size) else { return nil }
        var buffer = [UInt8](repeating: 0, count: Int(info.st_size))
        guard read(fd, &buffer, buffer.count) == buffer.count,
              let line = String(bytes: buffer, encoding: .ascii) else { return nil }
        let parts = line.split(separator: ":", omittingEmptySubsequences: false)
        guard parts.count == 2, parts[0] == String(expectedPID), parts[1].utf8.count == 64,
              parts[1].utf8.allSatisfy({ (48...57).contains($0) || (97...102).contains($0) }) else { return nil }
        return ("/tmp/pvp-sl-\(parts[1].prefix(32)).sock", Data(parts[1].suffix(32).utf8))
    }

    /// nil means no prompt has been sent and discovery can safely be retried.
    static func exchange(_ body: Data, marker: URL, expectedPID: pid_t) -> Outcome? {
        guard !body.isEmpty else { return .failed }
        guard body.count <= maximumBytes else { return .tooLong }
        guard let endpoint = capability(at: marker, expectedPID: expectedPID) else { return nil }
        let fd = socket(AF_UNIX, SOCK_STREAM, 0)
        guard fd >= 0 else { return nil }
        defer { close(fd) }
        var timeout = timeval(tv_sec: 9, tv_usec: 0)
        var enabled: Int32 = 1
        guard setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, socklen_t(MemoryLayout.size(ofValue: enabled))) == 0,
              setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size)) == 0,
              setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size)) == 0 else { return .unavailable }
        var address = sockaddr_un()
        address.sun_family = sa_family_t(AF_UNIX)
        let bytes = Array(endpoint.path.utf8) + [0]
        guard bytes.count <= MemoryLayout.size(ofValue: address.sun_path) else { return .unavailable }
        withUnsafeMutableBytes(of: &address.sun_path) { $0.copyBytes(from: bytes) }
        let connected = withUnsafePointer(to: &address) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                connect(fd, $0, socklen_t(MemoryLayout<sockaddr_un>.size))
            }
        }
        guard connected == 0 else { return nil }
        var uid: uid_t = 0, gid: gid_t = 0, pid: pid_t = 0
        var length = socklen_t(MemoryLayout<pid_t>.size)
        guard getpeereid(fd, &uid, &gid) == 0, uid == geteuid(),
              getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &length) == 0, pid == expectedPID else { return .unavailable }
        var frame = endpoint.key
        var n = UInt32(body.count).littleEndian
        withUnsafeBytes(of: &n) { frame.append(contentsOf: $0) }
        frame.append(body)
        let sent = frame.withUnsafeBytes { bytes -> Bool in
            var count = 0
            while count < bytes.count {
                let written = write(fd, bytes.baseAddress!.advanced(by: count), bytes.count - count)
                if written < 0 && errno == EINTR { continue }
                guard written > 0 else { return false }
                count += written
            }
            return true
        }
        var response: UInt8 = 0
        guard sent, read(fd, &response, 1) == 1 else { return .unconfirmed }
        switch response {
        case 83: return .saved     // S
        case 68: return .duplicate // D
        case 69: return .failed    // E
        default: return .unconfirmed
        }
    }
}
