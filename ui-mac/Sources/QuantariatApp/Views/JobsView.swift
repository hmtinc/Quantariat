import SwiftUI

struct JobsView: View {
    @Bindable var appState: AppState
    @State private var selectedJob: JobItem?
    @State private var liveOutput: String = ""
    @State private var pollTimer: Timer?

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack {
                Text("Jobs & Tasks")
                    .font(.largeTitle.bold())
                Spacer()
                RestoreTierInfoButton()
                Button("Run Tier-1") { appState.triggerJob("scan-tier1") }
                Button("Run Tier-2") { appState.triggerJob("scan-tier2") }
                Button("Run LLM Check") { appState.triggerJob("llm-gate") }
                Button("Clear Finished") { appState.clearFinishedJobs() }
                    .buttonStyle(.bordered)
                    .help("Remove completed, killed, and failed jobs from the list")
            }

            TierInfoBanner()

            if appState.jobs.isEmpty {
                VStack {
                    Spacer()
                    ContentUnavailableView(
                        "No Jobs Yet",
                        systemImage: "clock",
                        description: Text("Triggered jobs will appear here with PID, analyzed tickers, and exit status.")
                    )
                    Spacer()
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                Table(appState.jobs) {
                    TableColumn("Job", value: \.jobName)
                        .width(min: 95, ideal: 110)
                    TableColumn("PID") { item in Text("\(item.pid)").monospacedDigit() }
                        .width(min: 60, ideal: 70)
                    TableColumn("Status") { item in
                        Text(item.status.uppercased())
                            .font(.caption.bold())
                            .foregroundStyle(
                                item.status == "ok" ? .green :
                                item.status == "running" ? .blue :
                                item.status == "killed" ? .orange : .red
                            )
                            .id("st-\(item.id)-\(item.status)")
                    }
                    .width(min: 75, ideal: 85)
                    TableColumn("Exit") { item in
                        Text("\(item.exitCode)")
                            .monospacedDigit()
                            .id("ex-\(item.id)-\(item.exitCode)-\(item.status)")
                    }
                    .width(min: 45, ideal: 55)
                    TableColumn("Summary & Tickers") { item in
                        Text(item.summary.isEmpty ? "—" : item.summary)
                            .font(.caption.monospaced())
                            .lineLimit(2)
                            .help(item.summary)
                            .id("sm-\(item.id)-\(item.status)-\(item.summary)")
                    }
                    TableColumn("Actions") { item in
                        HStack(spacing: 6) {
                            if item.pid > 0 {
                                let available = item.hasLog ?? false
                                Button("Output") {
                                    startTailing(item)
                                }
                                .buttonStyle(.bordered)
                                .disabled(!available)
                                .help(available
                                      ? "Monitor stdout/stderr for PID \(item.pid)"
                                      : "No captured output for this run")
                            }
                            if item.status == "running" && item.pid > 0 {
                                Button("Kill") {
                                    appState.killJob(pid: item.pid)
                                }
                                .buttonStyle(.bordered)
                            }
                        }
                        .id("ac-\(item.id)-\(item.status)-\(item.hasLog ?? false)")
                    }
                    .width(min: 120, ideal: 140)
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            }

            if let job = selectedJob {
                let latestJob = appState.jobs.first(where: { $0.id == job.id }) ?? job
                VStack(alignment: .leading, spacing: 8) {
                    HStack {
                        Label("Live Output — \(latestJob.jobName) (PID \(latestJob.pid))", systemImage: "terminal")
                            .font(.headline)
                        Spacer()
                        Button("Refresh") {
                            liveOutput = appState.fetchJobLog(pid: latestJob.pid)
                            appState.refreshJobs()
                        }
                        .buttonStyle(.bordered)
                        Button("Close") {
                            stopTailing()
                        }
                        .buttonStyle(.bordered)
                    }

                    if !latestJob.summary.isEmpty {
                        Text("Input / Summary: \(latestJob.summary)")
                            .font(.caption.monospaced())
                            .foregroundStyle(.secondary)
                            .textSelection(.enabled)
                            .lineLimit(2)
                    }

                    ScrollView {
                        Text(liveOutput.isEmpty ? "(waiting for output…)" : liveOutput)
                            .font(.system(.caption, design: .monospaced))
                            .textSelection(.enabled)
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .padding(10)
                    }
                    .frame(height: 190)
                    .background(Color.black.opacity(0.25), in: RoundedRectangle(cornerRadius: 8))
                }
                .padding(12)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))
            }
        }
        .padding(24)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .task {
            // Auto-poll jobs every 2 seconds while Jobs & Tasks view is open so running
            // rows transition cleanly to OK / ERROR / KILLED without manual refresh.
            while !Task.isCancelled {
                appState.refreshJobs()
                try? await Task.sleep(for: .seconds(2))
            }
        }
        .onDisappear { stopTailing() }
    }

    private func startTailing(_ job: JobItem) {
        stopTailing()
        selectedJob = job
        liveOutput = appState.fetchJobLog(pid: job.pid)
        pollTimer = Timer.scheduledTimer(withTimeInterval: 1.5, repeats: true) { _ in
            Task { @MainActor in
                guard let current = selectedJob else { return }
                liveOutput = appState.fetchJobLog(pid: current.pid)
                appState.refreshJobs()
            }
        }
    }

    private func stopTailing() {
        pollTimer?.invalidate()
        pollTimer = nil
        selectedJob = nil
    }
}
