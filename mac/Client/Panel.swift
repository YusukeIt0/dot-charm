import SwiftUI

func textFor(_ key: String) -> String {
    MacLanguage.bundle.localizedString(forKey: key, value: nil, table: nil)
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
    let page: SetupPage
    let waitingForBrowser: Bool
    @ObservedObject var dot: DotForm
    var petDelivery: PetDelivery?
    var percent = 0
    let showDot: () -> Void
    let back: () -> Void
    let usbAction: () -> Void
    let perform: () -> Void
    let register: () -> Void
    @State private var help = false

    private var messageKey: String {
        stage == .idle && tailscale ? "detectedTailscale" : stage.rawValue
    }

    private var status: (String, Color) {
        switch stage {
        case .ready: return ("checkmark.circle.fill", .green)
        case .modelError, .admin, .offline, .unavailable, .unknown, .retry: return ("exclamationmark.circle.fill", .orange)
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
                Text(verbatim: "\(page.rawValue) / 3")
                    .font(.callout.monospacedDigit()).foregroundStyle(.secondary)
                if page == .network || (page == .dot && dot.step.help != nil) {
                    Button { help.toggle() } label: {
                        Image(systemName: "questionmark.circle").font(.system(size: 17))
                    }
                    .buttonStyle(.plain).foregroundStyle(.secondary)
                    .accessibilityLabel(textFor("help"))
                    .popover(isPresented: $help) {
                        Text(textFor(page == .dot ? dot.step.help ?? "dotIDHelp" : stage.helpKey)).fixedSize(horizontal: false, vertical: true)
                            .frame(width: 264, alignment: .leading).padding(18)
                    }
                }
            }
            if page == .dot {
                DotPanel(form: dot, session: dot.session, delivery: petDelivery, back: back)
            } else if page == .watch {
                HStack(spacing: 13) {
                    Image(systemName: "stopwatch").font(.system(size: 25, weight: .medium))
                        .foregroundStyle(Color.accentColor).accessibilityHidden(true)
                    VStack(alignment: .leading, spacing: 5) {
                        HStack(spacing: 5) {
                            Text("StopWatch").font(.system(size: 15, weight: .semibold))
                            if watch.verified && stage == .ready {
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
                    if stage != .ready && (watch.verified || [.install, .blank, .update].contains(watch)) {
                        Button(textFor("network"), action: back).controlSize(.large)
                    } else if let label = watch.button {
                        Button(textFor(label), action: usbAction).controlSize(.large)
                    }
                    if watch.verified && stage == .ready {
                        Button(textFor("nextDot"), action: showDot)
                            .buttonStyle(.borderedProminent).controlSize(.large)
                    }
                }
            } else {
                HStack(spacing: 13) {
                    Image(systemName: stage == .preparing || stage == .modelError ? "waveform" : "network").font(.system(size: 25, weight: .medium))
                        .foregroundStyle(Color.accentColor).accessibilityHidden(true)
                    VStack(alignment: .leading, spacing: 5) {
                        Text(stage == .preparing || stage == .modelError ? "Whisper small" : textFor("network")).font(.system(size: 15, weight: .semibold))
                        HStack(spacing: 5) {
                            if stage == .checking || stage == .preparing { ProgressView().controlSize(.small) }
                            else { Image(systemName: status.0).foregroundStyle(status.1).accessibilityHidden(true) }
                            Text(textFor(messageKey) + (stage == .preparing ? "  \(percent)%" : ""))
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
                    if stage == .checking || stage == .preparing {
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
    @ObservedObject var dot: DotForm
    var body: some View {
        ConnectionPanel(stage: connection.stage, tailscale: setup.tailscale,
                        watch: setup.watch, page: setup.page,
                        waitingForBrowser: connection.waitingForBrowser, dot: dot, petDelivery: connection.petDelivery, percent: connection.percent,
                        showDot: setup.showDot, back: {
            if setup.page == .dot { setup.showWatch() } else { setup.showNetwork() }
        }, usbAction: setup.perform, perform: {
            if connection.stage == .ready { setup.showWatch() }
            else { connection.perform() }
        }) {
            connection.register { NSWorkspace.shared.open($0) }
        }
        .task(id: setup.page) {
            if setup.page == .dot { await dot.open() } else { dot.clear() }
        }
    }
}
