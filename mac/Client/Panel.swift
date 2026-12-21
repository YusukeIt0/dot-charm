import SwiftUI

func textFor(_ key: String) -> String {
    Bundle.main.localizedString(forKey: key, value: nil, table: nil)
}

private struct USBActivity: View {
    @State private var started = Date()

    var body: some View {
        HStack(spacing: 6) {
            ProgressView().controlSize(.small)
            Text(started, style: .timer)
                .font(.callout.monospacedDigit()).foregroundStyle(.secondary)
                .frame(minWidth: 44, alignment: .trailing).fixedSize()
        }
    }
}

struct ConnectionPanel: View {
    let stage: Stage
    let tailscale: Bool
    let watch: WatchStage
    let showingWatch: Bool
    let waitingForBrowser: Bool
    let back: () -> Void
    let usbAction: () -> Void
    let perform: () -> Void
    let register: () -> Void
    @State private var help = false

    private var messageKey: String {
        if waitingForBrowser && (stage == .permission || stage == .signin) { return "browserReturn" }
        return stage == .idle && tailscale ? "detectedTailscale" : stage.rawValue
    }

    private var status: (String, Color) {
        switch stage {
        case .ready: return ("checkmark.circle.fill", .green)
        case .admin, .offline, .unavailable, .unknown, .retry: return ("exclamationmark.circle.fill", .orange)
        case .signature, .approval: return ("lock.fill", .orange)
        case .idle, .registering: return ("info.circle", .secondary)
        default: return ("clock", .accentColor)
        }
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 15) {
            HStack(spacing: 11) {
                Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 46, height: 46)
                    .accessibilityHidden(true)
                Text("Dot charm").font(.system(size: 23, weight: .semibold))
                Spacer()
                Text(showingWatch ? "2 / 2" : "1 / 2")
                    .font(.callout.monospacedDigit()).foregroundStyle(.secondary)
                if !showingWatch {
                    Button { help.toggle() } label: {
                        Image(systemName: "questionmark.circle").font(.system(size: 17))
                    }
                    .buttonStyle(.plain).foregroundStyle(.secondary)
                    .accessibilityLabel(textFor("help"))
                    .popover(isPresented: $help) {
                        Text(textFor(stage.helpKey)).fixedSize(horizontal: false, vertical: true)
                            .frame(width: 264, alignment: .leading).padding(18)
                    }
                }
            }
            if showingWatch {
                HStack(spacing: 13) {
                    Image(systemName: "stopwatch").font(.system(size: 25, weight: .medium))
                        .foregroundStyle(Color.accentColor).accessibilityHidden(true)
                    VStack(alignment: .leading, spacing: 5) {
                        HStack(spacing: 5) {
                            Text("StopWatch").font(.system(size: 15, weight: .semibold))
                            if watch == .current || watch == .installed {
                                Image(systemName: "checkmark.circle.fill").foregroundStyle(.green)
                                    .accessibilityHidden(true)
                            }
                        }
                        Text(textFor(watch.rawValue)).font(.system(size: 13)).foregroundStyle(.secondary)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                    Spacer(minLength: 0)
                    if watch.busy {
                        USBActivity()
                    }
                }
                .padding(18).frame(maxWidth: .infinity, minHeight: 86, alignment: .leading)
                .background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 13))
                .overlay(RoundedRectangle(cornerRadius: 13).stroke(Color(nsColor: .separatorColor), lineWidth: 0.5))
                HStack {
                    Button(textFor("back"), action: back).disabled(watch.busy)
                    Spacer()
                    if let label = watch.button {
                        Button(textFor(label), action: usbAction).controlSize(.large)
                    }
                    if watch == .current || watch == .installed {
                        Button(textFor("done")) { NSApp.keyWindow?.orderOut(nil) }
                            .buttonStyle(.borderedProminent).controlSize(.large)
                    }
                }
            } else {
                HStack(spacing: 13) {
                    Image(systemName: "network").font(.system(size: 25, weight: .medium))
                        .foregroundStyle(Color.accentColor).accessibilityHidden(true)
                    VStack(alignment: .leading, spacing: 5) {
                        Text(textFor("network")).font(.system(size: 15, weight: .semibold))
                        HStack(spacing: 5) {
                            if stage == .checking { ProgressView().controlSize(.small) }
                            else { Image(systemName: status.0).foregroundStyle(status.1).accessibilityHidden(true) }
                            Text(textFor(messageKey))
                                .font(.system(size: 13)).foregroundStyle(.secondary)
                                .fixedSize(horizontal: false, vertical: true)
                        }
                    }
                    Spacer(minLength: 0)
                }
                .padding(18).frame(maxWidth: .infinity, minHeight: 86, alignment: .leading)
                .background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 13))
                .overlay(RoundedRectangle(cornerRadius: 13).stroke(Color(nsColor: .separatorColor), lineWidth: 0.5))

                HStack {
                    Spacer()
                    if stage.beforeSignIn {
                        Button(textFor(stage == .idle ? "register" : "reopen"), action: register)
                            .controlSize(.large)
                    }
                    if stage == .checking {
                        Button(textFor(stage.action), action: perform).keyboardShortcut(.cancelAction)
                    } else {
                        Button(textFor(waitingForBrowser ? "refresh" : stage.action), action: perform)
                            .controlSize(.large).buttonStyle(.borderedProminent)
                            .keyboardShortcut(.defaultAction)
                    }
                }
            }
        }
        .padding(.horizontal, 28).padding(.bottom, 26).padding(.top, 15)
        .frame(width: 454)
    }
}
struct Home: View {
    @ObservedObject var connection: Connection
    @ObservedObject var setup: Setup
    var body: some View {
        ConnectionPanel(stage: connection.stage, tailscale: setup.tailscale,
                        watch: setup.watch, showingWatch: setup.showingWatch,
                        waitingForBrowser: connection.waitingForBrowser,
                        back: setup.showNetwork, usbAction: setup.perform, perform: {
            if connection.stage == .ready { setup.showWatch() }
            else { connection.perform() }
        }) {
            connection.register { NSWorkspace.shared.open($0) }
        }
    }
}
