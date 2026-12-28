import Foundation

public final class DaemonManager: @unchecked Sendable {
    private var managedProcess: Process?
    public private(set) var managedBinaryPath: String?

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
}
