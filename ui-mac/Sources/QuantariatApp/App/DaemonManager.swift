import Foundation

public final class DaemonManager: @unchecked Sendable {
    private var managedProcess: Process?
    public private(set) var managedBinaryPath: String?
    private var didStopLmStudio: Bool = false

    public init() {}

    public var isManagingProcess: Bool {
        managedProcess?.isRunning == true
    }

    public static func resolveDaemonBinary(bundleURL: URL = Bundle.main.bundleURL,
                                           workspaceHint: String? = nil) -> String? {
        let fm = FileManager.default
        let bundled = bundleURL.appendingPathComponent("Contents/Helpers/quantariat").path
        if fm.isExecutableFile(atPath: bundled) {
            return bundled
        }

        // Dev fallback paths relative to cwd / workspace hint
        var candidates: [String] = []
        if let hint = workspaceHint, !hint.isEmpty {
            candidates.append("\(hint)/engine/build/debug/quantariat")
            candidates.append("\(hint)/engine/build/release/quantariat")
        }
        let cwd = fm.currentDirectoryPath
        candidates.append("\(cwd)/code/engine/build/debug/quantariat")
        candidates.append("\(cwd)/engine/build/debug/quantariat")
        candidates.append("\(cwd)/../engine/build/debug/quantariat")
        candidates.append("\(cwd)/engine/build/release/quantariat")

        for path in candidates where fm.isExecutableFile(atPath: path) {
            return path
        }
        return nil
    }

    public static func resolveConfigPath(binaryPath: String,
                                         bundleURL: URL = Bundle.main.bundleURL) -> String? {
        let fm = FileManager.default
        // Check bundled runtime config first
        let bundledCfg = bundleURL.appendingPathComponent("Contents/Resources/runtime/configs/default.toml").path
        if fm.fileExists(atPath: bundledCfg) {
            return bundledCfg
        }

        // Walk upward from binary path (e.g. code/engine/build/debug/quantariat -> code/configs/default.toml)
        var url = URL(fileURLWithPath: binaryPath).deletingLastPathComponent()
        for _ in 0..<5 {
            let candidate = url.appendingPathComponent("configs/default.toml").path
            if fm.fileExists(atPath: candidate) {
                return candidate
            }
            url.deleteLastPathComponent()
        }
        return nil
    }

    @discardableResult
    public func startDaemon(socketPath: String = DaemonClient.defaultSocketPath) throws -> String {
        if isManagingProcess, let existing = managedBinaryPath {
            return existing
        }

        guard let binary = Self.resolveDaemonBinary() else {
            throw NSError(
                domain: "com.quantariat.daemon",
                code: 1,
                userInfo: [NSLocalizedDescriptionKey: "Could not find the quantariat daemon binary. Run code/ui-mac/update-daemon.sh first."]
            )
        }

        let proc = Process()
        proc.executableURL = URL(fileURLWithPath: binary)
        var args = ["daemon"]
        if let cfg = Self.resolveConfigPath(binaryPath: binary) {
            args.append("--config")
            args.append(cfg)
        }
        proc.arguments = args
        proc.standardOutput = FileHandle.nullDevice
        proc.standardError = FileHandle.nullDevice

        try proc.run()
        managedProcess = proc
        managedBinaryPath = binary

        // Wait up to ~3s for the Unix socket to appear
        let deadline = Date().addingTimeInterval(3.0)
        while Date() < deadline {
            if FileManager.default.fileExists(atPath: socketPath) {
                break
            }
            Thread.sleep(forTimeInterval: 0.1)
        }

        return binary
    }

    public func stopManagedDaemon() {
        guard let proc = managedProcess else { return }
        if proc.isRunning {
            proc.terminate()
            let deadline = Date().addingTimeInterval(2.0)
            while proc.isRunning && Date() < deadline {
                Thread.sleep(forTimeInterval: 0.05)
            }
        }
        managedProcess = nil
        managedBinaryPath = nil
    }

    public static func resolveLmsBinary() -> String? {
        let fm = FileManager.default
        let home = fm.homeDirectoryForCurrentUser.path
        let candidates = [
            "\(home)/.lmstudio/bin/lms",
            "/opt/homebrew/bin/lms",
            "/usr/local/bin/lms"
        ]
        for path in candidates where fm.isExecutableFile(atPath: path) {
            return path
        }
        return nil
    }

    public static func isLocalEndpoint(_ endpoint: String) -> Bool {
        let trimmed = endpoint.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let url = URL(string: trimmed.contains("://") ? trimmed : "http://\(trimmed)"),
              let host = url.host?.lowercased() else {
            return false
        }
        return host == "127.0.0.1" || host == "localhost" || host == "::1"
    }

    /// Fast (<50ms) loopback TCP check to see whether a local LM Studio server is listening.
    public func isLocalLmStudioRunning(endpoint: String = "http://127.0.0.1:1234") -> Bool {
        guard Self.isLocalEndpoint(endpoint) else { return false }
        let trimmed = endpoint.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let url = URL(string: trimmed.contains("://") ? trimmed : "http://\(trimmed)") else {
            return false
        }
        let port = UInt16(url.port ?? 1234)
        let fd = Darwin.socket(AF_INET, SOCK_STREAM, 0)
        guard fd >= 0 else { return false }
        defer { Darwin.close(fd) }

        var tv = timeval(tv_sec: 0, tv_usec: 250_000)
        _ = Darwin.setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))

        var addr = sockaddr_in()
        addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_port = port.bigEndian
        addr.sin_addr.s_addr = inet_addr("127.0.0.1")

        let rc = withUnsafePointer(to: &addr) { ptr in
            ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sockPtr in
                Darwin.connect(fd, sockPtr, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        return rc == 0
    }

    /// Unloads any local LM Studio models from RAM and stops the local LM Studio server.
    public func stopLocalLmStudio() {
        guard !didStopLmStudio else { return }
        didStopLmStudio = true
        guard let lms = Self.resolveLmsBinary() else { return }
        let runShort = { (args: [String]) in
            let proc = Process()
            proc.executableURL = URL(fileURLWithPath: lms)
            proc.arguments = args
            proc.standardOutput = FileHandle.nullDevice
            proc.standardError = FileHandle.nullDevice
            do {
                try proc.run()
                let deadline = Date().addingTimeInterval(2.5)
                while proc.isRunning && Date() < deadline {
                    Thread.sleep(forTimeInterval: 0.05)
                }
                if proc.isRunning { proc.terminate() }
            } catch {
                // Best-effort cleanup on app shutdown
            }
        }
        runShort(["unload", "--all"])
        runShort(["server", "stop"])
    }
}
