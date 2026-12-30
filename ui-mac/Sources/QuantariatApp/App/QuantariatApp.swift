import SwiftUI
import AppKit

@main
struct QuantariatApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var appDelegate
    @State private var appState = AppState()

    var body: some Scene {
        WindowGroup("Quantariat") {
            MainContentView(appState: appState)
                .frame(minWidth: 960, minHeight: 640)
                .task {
                    appDelegate.attach(appState: appState)
                    appState.refreshAll()
                    try? await Task.sleep(for: .milliseconds(600))
                    if !appState.isConnected {
                        appDelegate.promptToStartDaemonIfNeeded()
                    }
                    // Wait briefly for daemon config to load, then check if local LM Studio should start.
                    for _ in 0..<12 {
                        if appState.llmConfig != nil { break }
                        try? await Task.sleep(for: .milliseconds(250))
                        if appState.llmConfig == nil && !appState.isRefreshing {
                            appState.refreshAll()
                        }
                    }
                    appDelegate.promptToStartLmStudioIfNeeded()
                }
        }
        .defaultSize(width: 1120, height: 720)
    }
}

final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate, NSMenuDelegate {
    private weak var appState: AppState?
    private let daemonManager = DaemonManager()
    private var statusItem: NSStatusItem?
    private var showMenuItem: NSMenuItem?
    private var hideMenuItem: NSMenuItem?
    private weak var mainWindow: NSWindow?
    private var bypassConfirmOnce = false
    private var didCheckLmStudioOnLaunch = false
    private var didPromptLmStudioOnQuit = false

    func attach(appState: AppState) {
        self.appState = appState
        if statusItem == nil {
            setupMenuBarItem()
        }
        DispatchQueue.main.async {
            for window in NSApplication.shared.windows
            where !(window is NSPanel) && window.styleMask.contains(.titled) && window.canBecomeMain {
                window.delegate = self
                self.mainWindow = window
            }
            self.updateMenuVisibility()
        }
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        NSApplication.shared.setActivationPolicy(.regular)
        if let img = QuantariatIconLoader.loadAppIcon() {
            NSApplication.shared.applicationIconImage = img
        }
        NSApplication.shared.activate(ignoringOtherApps: true)
        setupMenuBarItem()
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool {
        false
    }

    private func makeMenuBarMarkImage() -> NSImage {
        let size = NSSize(width: 18, height: 18)
        let img = NSImage(size: size, flipped: true) { rect in
            let s = min(rect.width, rect.height) / 40.0
            NSColor.black.setStroke()
            NSColor.black.setFill()

            // Bold monochrome Quantariat Q mark (adapted from research/quantariat-mark.svg)
            let circleRect = NSRect(x: 4.5 * s, y: 4.5 * s, width: 26.0 * s, height: 26.0 * s)
            let circle = NSBezierPath(ovalIn: circleRect)
            circle.lineWidth = 3.6 * s
            circle.lineCapStyle = .round
            circle.stroke()

            let tail = NSBezierPath()
            tail.move(to: NSPoint(x: 21.5 * s, y: 23.0 * s))
            tail.line(to: NSPoint(x: 35.5 * s, y: 34.5 * s))
            tail.lineWidth = 3.8 * s
            tail.lineCapStyle = .round
            tail.stroke()

            let dotRect = NSRect(x: 30.8 * s, y: 4.5 * s, width: 5.2 * s, height: 5.2 * s)
            let dot = NSBezierPath(ovalIn: dotRect)
            dot.fill()
            return true
        }
        img.isTemplate = true
        return img
    }

    private func setupMenuBarItem() {
        let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        if let button = item.button {
            button.image = makeMenuBarMarkImage()
            button.imagePosition = .imageOnly
            button.toolTip = "Quantariat"
        }

        let menu = NSMenu()
        menu.delegate = self
        let showItem = NSMenuItem(title: "Open Quantariat", action: #selector(showMainWindow), keyEquivalent: "o")
        showItem.target = self
        menu.addItem(showItem)
        showMenuItem = showItem

        let hideItem = NSMenuItem(title: "Hide to Menu Bar", action: #selector(hideToMenuBar), keyEquivalent: "h")
        hideItem.target = self
        menu.addItem(hideItem)
        hideMenuItem = hideItem

        menu.addItem(.separator())

        let scanItem = NSMenuItem(title: "Run Tier-1 Scan", action: #selector(runTier1Scan), keyEquivalent: "")
        scanItem.target = self
        menu.addItem(scanItem)

        let newsItem = NSMenuItem(title: "Fetch News Now", action: #selector(fetchNewsNow), keyEquivalent: "")
        newsItem.target = self
        menu.addItem(newsItem)

        let optionsItem = NSMenuItem(title: "Refresh Options Now", action: #selector(refreshOptionsNow), keyEquivalent: "")
        optionsItem.target = self
        menu.addItem(optionsItem)

        let publishItem = NSMenuItem(title: "Publish Website Now", action: #selector(publishWebsiteNow), keyEquivalent: "")
        publishItem.target = self
        menu.addItem(publishItem)

        menu.addItem(.separator())

        let quitItem = NSMenuItem(title: "Quit Quantariat", action: #selector(quitFromMenu), keyEquivalent: "q")
        quitItem.target = self
        menu.addItem(quitItem)

        item.menu = menu
        statusItem = item
    }

    private func mainAppWindows() -> [NSWindow] {
        var found = NSApplication.shared.windows.filter { win in
            !(win is NSPanel) && win.styleMask.contains(.titled) && win.canBecomeMain
        }
        if let mw = mainWindow, !found.contains(where: { $0 === mw }) {
            found.append(mw)
        }
        return found
    }

    private func updateMenuVisibility() {
        let hasVisibleWindow = mainAppWindows().contains { $0.isVisible && !$0.isMiniaturized }
        showMenuItem?.isHidden = hasVisibleWindow
        hideMenuItem?.isHidden = !hasVisibleWindow
    }

    func menuWillOpen(_ menu: NSMenu) {
        updateMenuVisibility()
    }

    @objc private func showMainWindow() {
        DispatchQueue.main.async {
            NSApplication.shared.setActivationPolicy(.regular)
            NSApplication.shared.unhide(nil)
            let targets = self.mainAppWindows()
            for window in targets {
                if window.isMiniaturized { window.deminiaturize(nil) }
                window.orderFrontRegardless()
                window.makeKeyAndOrderFront(nil)
            }
            NSApplication.shared.activate(ignoringOtherApps: true)
            self.updateMenuVisibility()
            Task { @MainActor in
                self.appState?.refreshAll()
            }
        }
    }

    @objc private func hideToMenuBar() {
        for window in mainAppWindows() {
            mainWindow = window
            window.orderOut(nil)
        }
        updateMenuVisibility()
    }

    @objc private func runTier1Scan() {
        Task { @MainActor in
            appState?.triggerJob("scan-tier1")
        }
    }

    @objc private func fetchNewsNow() {
        Task { @MainActor in
            appState?.triggerJob("news-refresh")
        }
    }

    @objc private func refreshOptionsNow() {
        Task { @MainActor in
            appState?.triggerJob("options-refresh")
        }
    }

    @objc private func publishWebsiteNow() {
        Task { @MainActor in
            appState?.triggerJob("publish")
        }
    }

    @objc private func quitFromMenu() {
        NSApplication.shared.terminate(nil)
    }

    func promptToStartDaemonIfNeeded() {
        guard !daemonManager.isManagingProcess else { return }
        if CommandLine.arguments.contains("--auto-start-daemon") {
            do {
                let path = try daemonManager.startDaemon()
                Task { @MainActor in
                    appState?.feedbackMessage = "Auto-started daemon (\(URL(fileURLWithPath: path).lastPathComponent))"
                    appState?.refreshAll()
                }
            } catch {
                Task { @MainActor in
                    appState?.lastError = error.localizedDescription
                }
            }
            return
        }
        let alert = NSAlert()
        alert.alertStyle = .informational
        alert.messageText = "Start Quantariat Daemon?"
        alert.informativeText = "The local quantariat daemon is not currently running. Would you like Quantariat to start it now?"
        alert.addButton(withTitle: "Start Daemon")
        alert.addButton(withTitle: "Not Now")

        if alert.runModal() == .alertFirstButtonReturn {
            do {
                let path = try daemonManager.startDaemon()
                Task { @MainActor in
                    appState?.feedbackMessage = "Started daemon (\(URL(fileURLWithPath: path).lastPathComponent))"
                    appState?.refreshAll()
                }
            } catch {
                Task { @MainActor in
                    appState?.lastError = error.localizedDescription
                }
            }
        }
    }

    func promptToStartLmStudioIfNeeded() {
        guard !didCheckLmStudioOnLaunch else { return }
        let llmCfg = MainActor.assumeIsolated { appState?.llmConfig }
        guard let cfg = llmCfg else { return }
        didCheckLmStudioOnLaunch = true

        guard cfg.lmstudioEnabled == true else { return }
        let endpoint = (cfg.lmstudioEndpoint?.isEmpty == false ? cfg.lmstudioEndpoint! : "http://127.0.0.1:1234")
        guard DaemonManager.isLocalEndpoint(endpoint) else { return }
        guard !daemonManager.isLocalLmStudioRunning(endpoint: endpoint) else { return }

        if CommandLine.arguments.contains("--auto-start-lmstudio") {
            Task { @MainActor in
                appState?.startLmStudioServer(endpoint: endpoint)
            }
            return
        }

        let alert = NSAlert()
        alert.alertStyle = .informational
        alert.messageText = "Start Local LM Studio Server?"
        alert.informativeText = "LM Studio is enabled in LLM Gate settings, but the local server at \(endpoint) is not currently running. Would you like Quantariat to start it now?"
        alert.addButton(withTitle: "Start LM Studio Server")
        alert.addButton(withTitle: "Not Now")

        if alert.runModal() == .alertFirstButtonReturn {
            Task { @MainActor in
                appState?.startLmStudioServer(endpoint: endpoint)
            }
        }
    }

    private func promptToStopLmStudioIfRunning() {
        guard !didPromptLmStudioOnQuit else { return }
        didPromptLmStudioOnQuit = true
        let endpoint = MainActor.assumeIsolated {
            appState?.llmConfig?.lmstudioEndpoint
        } ?? "http://127.0.0.1:1234"
        guard daemonManager.isLocalLmStudioRunning(endpoint: endpoint) else { return }

        let alert = NSAlert()
        alert.alertStyle = .informational
        alert.messageText = "Stop Local LM Studio Server?"
        alert.informativeText = "A local LM Studio server is currently running at \(endpoint). Would you like to unload local models from memory and stop LM Studio before quitting?"
        alert.addButton(withTitle: "Unload & Stop LM Studio")
        alert.addButton(withTitle: "Keep LM Studio Running")

        if alert.runModal() == .alertFirstButtonReturn {
            daemonManager.stopLocalLmStudio()
        }
    }

    func windowShouldClose(_ sender: NSWindow) -> Bool {
        if bypassConfirmOnce { return true }
        let alert = NSAlert()
        alert.alertStyle = .informational
        alert.messageText = "Close Quantariat Window?"
        alert.informativeText = daemonManager.isManagingProcess
            ? "You can hide Quantariat to the menu bar to keep the daemon running in the background, or quit and stop the daemon."
            : "You can hide Quantariat to the menu bar, or quit the app."
        alert.addButton(withTitle: "Hide to Menu Bar")
        alert.addButton(withTitle: daemonManager.isManagingProcess ? "Quit & Stop Daemon" : "Quit")
        alert.addButton(withTitle: "Cancel")

        let choice = alert.runModal()
        if choice == .alertFirstButtonReturn {
            hideToMenuBar()
            return false
        } else if choice == .alertSecondButtonReturn {
            bypassConfirmOnce = true
            promptToStopLmStudioIfRunning()
            daemonManager.stopManagedDaemon()
            NSApplication.shared.terminate(nil)
            return true
        }
        return false
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        if bypassConfirmOnce {
            promptToStopLmStudioIfRunning()
            daemonManager.stopManagedDaemon()
            return .terminateNow
        }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Quit Quantariat?"
        alert.informativeText = daemonManager.isManagingProcess
            ? "Quitting will stop the Quantariat daemon that this app started."
            : "Closing the app will exit the UI. Any daemon started in a separate terminal will keep running."
        alert.addButton(withTitle: "Quit")
        alert.addButton(withTitle: "Cancel")

        if alert.runModal() == .alertFirstButtonReturn {
            bypassConfirmOnce = true
            promptToStopLmStudioIfRunning()
            daemonManager.stopManagedDaemon()
            return .terminateNow
        }
        return .terminateCancel
    }

    func applicationWillTerminate(_ notification: Notification) {
        daemonManager.stopManagedDaemon()
    }
}

enum QuantariatIconLoader {
    static func loadAppIcon() -> NSImage? {
        if let url = Bundle.module.url(forResource: "quantariat-icon-1024",
                                       withExtension: "png",
                                       subdirectory: "Resources"),
           let img = NSImage(contentsOf: url) {
            return img
        }
        if let url = Bundle.main.url(forResource: "quantariat-icon-1024", withExtension: "png"),
           let img = NSImage(contentsOf: url) {
            return img
        }
        if let url = Bundle.main.url(forResource: "AppIcon", withExtension: "icns"),
           let img = NSImage(contentsOf: url) {
            return img
        }
        if let url = Bundle.main.url(forResource: "quantariat-icon-1024", withExtension: "png", subdirectory: "Resources"),
           let img = NSImage(contentsOf: url) {
            return img
        }
        if let resourceURL = Bundle.main.resourceURL {
            let candidates = [
                resourceURL.appendingPathComponent("QuantariatApp_QuantariatApp.bundle/Resources/quantariat-icon-1024.png"),
                resourceURL.appendingPathComponent("Resources/quantariat-icon-1024.png"),
                resourceURL.appendingPathComponent("quantariat-icon-1024.png")
            ]
            for url in candidates {
                if let img = NSImage(contentsOf: url) {
                    return img
                }
            }
        }
        return nil
    }
}

struct MainContentView: View {
    @Bindable var appState: AppState

    var body: some View {
        NavigationSplitView {
            VStack(spacing: 0) {
                HStack(spacing: 10) {
                    QuantariatMarkView(size: 28)
                        .padding(4)
                        .background(Color.black, in: RoundedRectangle(cornerRadius: 7))
                        .overlay(
                            RoundedRectangle(cornerRadius: 7)
                                .stroke(Color.white.opacity(0.14), lineWidth: 1)
                        )
                    VStack(alignment: .leading, spacing: 1) {
                        Text("Quantariat")
                            .font(.headline)
                        Text("Paper Engine")
                            .font(.caption2)
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                }
                .padding(.horizontal, 14)
                .padding(.top, 10)
                .padding(.bottom, 8)

                List(selection: $appState.selectedTab) {
                    ForEach(SidebarSection.allCases) { section in
                        Section(section.rawValue) {
                            ForEach(section.tabs) { tab in
                                Label(tab.rawValue, systemImage: tab.systemImage)
                                    .lineLimit(1)
                                    .tag(tab)
                            }
                        }
                    }
                }
                .listStyle(.sidebar)
            }
            .navigationSplitViewColumnWidth(min: 210, ideal: 230, max: 270)
            .safeAreaInset(edge: .bottom) {
                HStack(spacing: 8) {
                    Circle()
                        .fill(appState.isConnected ? Color.green : Color.orange)
                        .frame(width: 8, height: 8)
                    Text(appState.isConnected ? "Daemon Connected" : "Daemon Offline")
                        .font(.caption)
                        .lineLimit(1)
                        .foregroundStyle(.secondary)
                    Spacer()
                    Button {
                        appState.refreshAll()
                    } label: {
                        Image(systemName: "arrow.clockwise")
                    }
                    .buttonStyle(.borderless)
                    .help("Refresh")
                }
                .padding(.horizontal, 14)
                .padding(.vertical, 10)
            }
        } detail: {
            VStack(spacing: 0) {
                if let err = appState.lastError {
                    HStack {
                        Image(systemName: "exclamationmark.triangle.fill")
                            .foregroundStyle(.orange)
                        Text(err)
                            .font(.caption)
                        Spacer()
                        Button("Dismiss") { appState.lastError = nil }
                            .buttonStyle(.link)
                            .font(.caption)
                    }
                    .padding(10)
                    .background(.orange.opacity(0.12))
                }
                if let msg = appState.feedbackMessage {
                    HStack {
                        Image(systemName: "checkmark.circle.fill")
                            .foregroundStyle(.green)
                        Text(msg)
                            .font(.caption)
                        Spacer()
                        Button("Dismiss") { appState.feedbackMessage = nil }
                            .buttonStyle(.link)
                            .font(.caption)
                    }
                    .padding(10)
                    .background(.green.opacity(0.12))
                }

                Group {
                    switch appState.selectedTab {
                    case .overview: OverviewView(appState: appState)
                    case .universe: UniverseView(appState: appState)
                    case .jobs: JobsView(appState: appState)
                    case .algos: AlgosView(appState: appState)
                    case .backtest: BacktestView(appState: appState)
                    case .news: NewsView(appState: appState)
                    case .options: OptionsView(appState: appState)
                    case .llmGate: LlmGateView(appState: appState)
                    case .brokerRisk: BrokerRiskView(appState: appState)
                    case .publish: PublishView(appState: appState)
                    case .schedule: ScheduleView(appState: appState)
                    case .logs: LogsView(appState: appState)
                    }
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
            }
        }
    }
}
