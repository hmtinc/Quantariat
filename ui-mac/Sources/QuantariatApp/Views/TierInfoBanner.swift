import SwiftUI

struct TierInfoBanner: View {
    @AppStorage("dismissedTierInfoBanner") private var isDismissed: Bool = false

    var body: some View {
        if !isDismissed {
            HStack(alignment: .top, spacing: 12) {
                Image(systemName: "info.circle.fill")
                    .font(.title3)
                    .foregroundStyle(.blue)
                    .padding(.top, 1)

                VStack(alignment: .leading, spacing: 4) {
                    Text("Polling Tiers")
                        .font(.subheadline.bold())
                        .foregroundStyle(.primary)
                    Text("**Tier 1 (Hot):** Open positions, active candidates, mega-caps, and today's top movers — polled every few minutes during market hours.")
                        .font(.caption)
                        .foregroundStyle(.primary.opacity(0.85))
                    Text("**Tier 2 (Warm):** High-liquidity names near a signal threshold or showing unusual volume — polled about once per hour.")
                        .font(.caption)
                        .foregroundStyle(.primary.opacity(0.85))
                    Text("**Tier 3 (Cold):** Rest of the universe — refreshed once daily after market close.")
                        .font(.caption)
                        .foregroundStyle(.primary.opacity(0.75))
                }

                Spacer(minLength: 8)

                Button {
                    withAnimation(.easeOut(duration: 0.2)) {
                        isDismissed = true
                    }
                } label: {
                    Image(systemName: "xmark")
                        .font(.caption.bold())
                        .foregroundStyle(.blue)
                        .padding(4)
                }
                .buttonStyle(.borderless)
                .help("Dismiss")
            }
            .padding(14)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(Color.blue.opacity(0.14), in: RoundedRectangle(cornerRadius: 10))
            .overlay(
                RoundedRectangle(cornerRadius: 10)
                    .stroke(Color.blue.opacity(0.35), lineWidth: 1)
            )
        }
    }
}

struct RestoreTierInfoButton: View {
    @AppStorage("dismissedTierInfoBanner") private var isDismissed: Bool = false

    var body: some View {
        if isDismissed {
            Button {
                withAnimation(.easeOut(duration: 0.2)) {
                    isDismissed = false
                }
            } label: {
                Label("Tier Info", systemImage: "info.circle")
            }
            .buttonStyle(.bordered)
            .help("Show polling tier explanation")
        }
    }
}
