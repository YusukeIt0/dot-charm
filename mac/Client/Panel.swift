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
    var maintenance = false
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
                Text(textFor(["macStep", "watchStep", "dotSettings"][page.step - 1]))
                    .font(.callout).foregroundStyle(.secondary)
                HStack(spacing: 4) {
                    ForEach(1...3, id: \.self) { n in
                        Capsule().fill(n <= page.step ? Color.accentColor : Color.secondary.opacity(0.25))
                            .frame(width: 14, height: 5)
                    }
                }.accessibilityLabel("\(page.step) / 3")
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
            } else if page == .wifi {
                VStack(alignment: .leading, spacing: 13) {
                    Label(textFor("watchWiFiTitle"), systemImage: "wifi")
                        .font(.system(size: 17, weight: .semibold))
                    Text(textFor("watchWiFiGuide")).lineSpacing(5)
                        .fixedSize(horizontal: false, vertical: true)
                }.padding(18).frame(maxWidth: .infinity, alignment: .leading).cardSurface()
                HStack {
                    Button(textFor("back"), action: back).buttonStyle(.link)
                    Spacer()
                    Button(textFor("dotNext"), action: showDot).controlSize(.large).buttonStyle(.borderedProminent)
                }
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
                .padding(18).frame(maxWidth: .infinity, minHeight: 132, alignment: .leading)
                .background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 13))
                .overlay(RoundedRectangle(cornerRadius: 13).stroke(Color(nsColor: .separatorColor), lineWidth: 0.5))
                HStack {
                    Button(textFor("back"), action: back).buttonStyle(.link).disabled(watch.busy)
                    Spacer()
                    if stage != .ready && (watch.verified || [.install, .blank, .update, .needsNetwork].contains(watch)) {
                        Button(textFor("network"), action: back).controlSize(.large)
                    } else if let label = watch.button {
                        Button(textFor(label), action: usbAction).controlSize(.large).buttonStyle(.borderedProminent)
                    }
                    if watch.verified && stage == .ready && !maintenance {
                        Button(textFor("watchWiFiTitle"), action: showDot)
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
                .padding(18).frame(maxWidth: .infinity, minHeight: 132, alignment: .leading)
                .background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 13))
                .overlay(RoundedRectangle(cornerRadius: 13).stroke(Color(nsColor: .separatorColor), lineWidth: 0.5))

                HStack {
                    if !tailscale && stage == .idle {
                        Button(textFor("loginExisting"), action: perform).buttonStyle(.link)
                        Spacer()
                        Button(textFor("registerNew"), action: register).controlSize(.large)
                            .buttonStyle(.borderedProminent).keyboardShortcut(.defaultAction)
                    } else {
                        if stage.beforeSignIn {
                            Button(textFor(stage == .idle ? "register" : "reopen"), action: register)
                                .controlSize(.large)
                        }
                        Spacer()
                        if stage == .checking || stage == .preparing {
                            Button(textFor(stage.action), action: perform).keyboardShortcut(.cancelAction)
                        } else {
                            Button(textFor(waitingForBrowser ? "refresh" : stage.beforeSignIn ? "loginService" : stage.action), action: perform)
                                .controlSize(.large).buttonStyle(.borderedProminent)
                                .keyboardShortcut(.defaultAction)
                        }
                    }
                }
            }
        }
        .padding(.horizontal, 28).padding(.bottom, 26).padding(.top, 15)
        .frame(width: 466)
    }
}

struct Home: View {
    @ObservedObject var connection: Connection
    @ObservedObject var setup: Setup
    @ObservedObject var dot: DotForm
    @ObservedObject var session: DotSession
    @ObservedObject var updates: MacUpdates
    let removal = AppRemoval()
    @State private var showingPet = false
    @State private var replacePet = false
    @State private var removalFailed = false

    private func main() { setup.returnToMain(connection.stage, dot) }
    private func toggle() {
        if setup.stopped { setup.startOverNetwork(connection) }
        else { setup.stop(connection, dot) }
    }

    private func back() {
        if setup.editing || setup.maintenance { main(); return }
        switch setup.page {
        case .dot:
            if setup.enabled { main() }
            else { setup.showWiFi() }
        case .wifi: setup.showWatch()
        default: setup.showNetwork()
        }
    }

    var body: some View {
        if let panel = updates.panel {
            MacUpdatePanel(panel: panel, version: updates.version, close: updates.close,
                           install: updates.install, retry: { updates.close(); updates.check() })
        } else {
            content
                .onChange(of: setup.page) { _, _ in showingPet = false }
                .onChange(of: session.status) { _, _ in showingPet = false }
        }
    }

    @ViewBuilder private var content: some View {
        switch setup.page {
        case .network, .watch, .dot, .wifi:
            ConnectionPanel(stage: connection.stage, tailscale: setup.tailscale,
                watch: setup.watch, page: setup.page, waitingForBrowser: connection.waitingForBrowser,
                dot: dot, petDelivery: connection.petDelivery, percent: connection.percent,
                showDot: {
                    if setup.page == .wifi {
                        setup.showDot()
                        setup.openDot(dot, connect: true)
                    } else { setup.showWiFi() }
                }, back: back, usbAction: setup.perform,
                perform: { setup.performNetwork(connection, dot) },
                register: { connection.register { NSWorkspace.shared.open($0) } },
                maintenance: setup.maintenance)
        case .home:
            if connection.stage == .offline {
                Notice(icon: "wifi.slash", title: "offline", message: "autoRetry", action: "settings",
                       perform: { setup.showSettings(dot) })
            } else {
                Dashboard(version: updates.version,
                          status: Setup.statusLabel(connection.stage, session.status, stopped: setup.stopped),
                          watch: connection.watchContact, settings: { setup.showSettings(dot) },
                          updateAvailable: updates.available, watchOffer: connection.watchOffer,
                          watchUpdate: connection.watchUpdate, installWatch: connection.installWatch)
            }
        case .settings:
            if showingPet && session.status == .confirmed {
                PetSyncPanel(state: replacePet ? .confirm : session.petSync, refresh: {
                    replacePet = false
                    session.syncPet()
                }, close: {
                    if !replacePet { session.resetPetResult() }
                    showingPet = false
                }, home: { showingPet = false; main() }, change: { replacePet = true })
            } else {
                SettingsPanel(canEdit: connection.stage == .ready && setup.canResumeDot,
                              stopped: setup.stopped, back: main,
                              usb: { setup.showWatch(fromMenu: true) },
                              edit: { setup.openDot(dot, connect: false, edit: true) },
                              toggle: toggle, remove: setup.showUninstall, update: updates.check,
                              updateEnabled: updates.configured,
                              pet: session.status == .confirmed ? { replacePet = false; showingPet = true } : nil)
            }
        case .welcome:
            Notice(icon: "checkmark.circle.fill", title: "welcome", message: "howToTalk",
                   action: "begin", perform: main)
        case .interrupted:
            Notice(icon: "arrow.uturn.forward", title: "incomplete",
                   message: setup.canResumeDot ? "dotNextStep" : "watchWiFiGuide", action: "continueSetup") {
                setup.continueSetup(dot)
            }
        case .stopped:
            Notice(icon: "pause.circle", title: "stopped", message: "manualOnly", action: "resume", perform: toggle)
        case .uninstall:
            Notice(icon: "trash", title: "removeTitle", message: "removeDetails", action: "uninstall",
                   destructive: true, cancel: setup.cancelUninstall) {
                guard !setup.watch.busy, !dot.saving else { return }
                do {
                    try removal.moveToTrash()
                    setup.stop(connection, dot)
                    NSApp.terminate(nil)
                } catch { removalFailed = true }
            }.alert(textFor("removeFailed"), isPresented: $removalFailed) {}
        }
    }
}
