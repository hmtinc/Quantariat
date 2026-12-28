import SwiftUI
import AppKit

struct PublishView: View {
    @Bindable var appState: AppState

    @State private var publishEnabled: Bool = false
    @State private var gitRepoPath: String = ""
    @State private var publishSubfolder: String = "quantariat"
    @State private var loadedPublish: Bool = false

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Publish")
                            .font(.largeTitle.bold())
                        Text("Configure where Quantariat writes and pushes static JSON snapshots.")
                            .font(.callout)
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                    Button("Publish Now") {
                        appState.triggerJob("publish")
                    }
                    .buttonStyle(.borderedProminent)
                    .disabled(gitRepoPath.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                }

                Divider()

                // Yellow git auth warning banner
                HStack(alignment: .top, spacing: 12) {
                    Image(systemName: "exclamationmark.triangle.fill")
                        .font(.title3)
                        .foregroundStyle(.yellow)
                        .padding(.top, 1)
                    VStack(alignment: .leading, spacing: 4) {
                        Text("Git Credentials Required")
                            .font(.subheadline.bold())
                        Text("Make sure SSH key or credential authentication is already configured for your target repository so `git push` works without prompts. Otherwise, publish jobs will fail. Setup steps vary by git provider.")
                            .font(.caption)
                            .foregroundStyle(.primary.opacity(0.88))
                    }
                    Spacer()
                }
                .padding(14)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(Color.yellow.opacity(0.14), in: RoundedRectangle(cornerRadius: 10))
                .overlay(
                    RoundedRectangle(cornerRadius: 10)
                        .stroke(Color.yellow.opacity(0.4), lineWidth: 1)
                )

                VStack(alignment: .leading, spacing: 14) {
                    HStack {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Git Site Publish Target")
                                .font(.headline)
                            Text("Snapshots are committed with message “Quantariat snapshot” and pushed automatically every 20 minutes when enabled.")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                        Spacer()
                        Toggle("Auto-publish", isOn: $publishEnabled)
                            .toggleStyle(.switch)
                            .labelsHidden()
                            .onChange(of: publishEnabled) { _, newVal in
                                guard loadedPublish else { return }
                                if appState.publishConfig?.publishEnabled != newVal {
                                    appState.savePublishConfig(PublishConfigSnapshot(
                                        publishEnabled: newVal,
                                        gitRepoPath: gitRepoPath.trimmingCharacters(in: .whitespacesAndNewlines),
                                        publishSubfolder: publishSubfolder.trimmingCharacters(in: .whitespacesAndNewlines)
                                    ))
                                }
                            }
                    }

                    HStack(spacing: 10) {
                        Text("Git Repo Path")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                            .frame(width: 105, alignment: .leading)
                        TextField("/path/to/your-site-repo", text: $gitRepoPath)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(.body, design: .monospaced))
                        Button("Browse…") {
                            pickRepoFolder()
                        }
                        .buttonStyle(.bordered)
                    }

                    HStack(spacing: 10) {
                        Text("Subfolder")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                            .frame(width: 105, alignment: .leading)
                        TextField("quantariat", text: $publishSubfolder)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(.body, design: .monospaced))
                        Spacer()
                        Button("Save Publish Config") {
                            appState.savePublishConfig(PublishConfigSnapshot(
                                publishEnabled: publishEnabled,
                                gitRepoPath: gitRepoPath.trimmingCharacters(in: .whitespacesAndNewlines),
                                publishSubfolder: publishSubfolder.trimmingCharacters(in: .whitespacesAndNewlines)
                            ))
                        }
                        .buttonStyle(.borderedProminent)
                    }
                }
                .padding(16)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))
            }
            .padding(24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .onAppear {
            if !loadedPublish {
                syncPublish()
                loadedPublish = true
            }
        }
        .onChange(of: appState.publishConfig) { _, _ in
            syncPublish()
        }
    }

    private func syncPublish() {
        guard let p = appState.publishConfig else { return }
        publishEnabled = p.publishEnabled
        gitRepoPath = p.gitRepoPath
        publishSubfolder = p.publishSubfolder
    }

    private func pickRepoFolder() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = false
        panel.canChooseDirectories = true
        panel.allowsMultipleSelection = false
        panel.prompt = "Select Git Repo"
        if panel.runModal() == .OK, let url = panel.url {
            gitRepoPath = url.path
        }
    }
}
