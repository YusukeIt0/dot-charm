import SwiftUI

struct Dashboard: View {
    let version: String
    let status: String
    let watch: WatchContact
    let settings: () -> Void
    var updateAvailable = false
    var watchOffer: UInt32?
    var watchUpdate: WatchUpdate?
    var installWatch: (UInt32) -> Void = { _ in }
    @State private var confirming: UInt32?

    private var contact: String {
        guard status == "connected" else { return "checking" }
        switch watch {
        case .recent: return "watchSeen"
        case .silent: return "watchSilent"
        case .unknown: return "watchUnknown"
        }
    }

    private func row(_ icon: String, _ label: String, _ value: String) -> some View {
        HStack(spacing: 12) {
            Image(systemName: icon).font(.system(size: 20)).foregroundStyle(Color.accentColor)
                .frame(width: 26).accessibilityHidden(true)
            Text(label).font(.system(size: 15, weight: .medium))
            Spacer()
            Text(value).foregroundStyle(.secondary).multilineTextAlignment(.trailing)
                .fixedSize(horizontal: false, vertical: true)
        }
        .padding(.horizontal, 18).frame(minHeight: 58)
    }

    var body: some View {
        VStack(spacing: 22) {
            HStack(spacing: 11) {
                Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 52, height: 52)
                    .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 4) {
                    Text("Dot charm").font(.system(size: 23, weight: .semibold))
                    HStack(spacing: 6) {
                        if status == "checking" {
                            ProgressView().controlSize(.small)
                        } else {
                            Circle().fill(status == "connected" ? Color.green : .orange).frame(width: 9, height: 9)
                        }
                        Text(textFor(status)).foregroundStyle(.secondary)
                    }
                }
                Spacer()
                Button(action: settings) {
                    Image(systemName: "gearshape").font(.system(size: 21)).frame(width: 38, height: 38)
                        .contentShape(Rectangle())
                }.buttonStyle(.plain).foregroundStyle(.secondary)
                    .overlay(alignment: .topTrailing) {
                        if updateAvailable {
                            Circle().fill(Color.accentColor).frame(width: 9, height: 9).padding(3)
                                .allowsHitTesting(false)
                        }
                    }
                    .accessibilityLabel(textFor("settings")).help(textFor("settings"))
            }
            VStack(spacing: 0) {
                if updateAvailable {
                    Button(action: settings) {
                        row("macbook", textFor("macApp"), textFor("macAvailable")).contentShape(Rectangle())
                    }.buttonStyle(.plain)
                } else {
                    row("macbook", textFor("macApp"), version)
                }
                Divider().padding(.leading, 55)
                HStack(spacing: 9) {
                    Image(systemName: "stopwatch").font(.system(size: 20)).foregroundStyle(Color.accentColor)
                        .frame(width: 26).accessibilityHidden(true)
                    Text("StopWatch").font(.system(size: 15, weight: .medium))
                    Spacer(minLength: 4)
                    if let update = watchUpdate {
                        if update.active { ProgressView().controlSize(.small) }
                        if update == .watchUpdated {
                            Image(systemName: "checkmark.circle.fill").foregroundStyle(.green)
                        }
                        Text(textFor(update.rawValue)).multilineTextAlignment(.trailing)
                            .foregroundStyle(update == .watchUpdated ? Color.primary : Color.secondary)
                            .fixedSize(horizontal: false, vertical: true)
                    } else if watchOffer == nil || status != "connected" || watch != .recent {
                        Text(textFor(contact)).foregroundStyle(.secondary).multilineTextAlignment(.trailing)
                    }
                    if let build = watchOffer, status == "connected", watch == .recent,
                       watchUpdate == nil || watchUpdate?.retry == true {
                        Button(textFor(watchUpdate == nil ? "watchInstall" : "watchRetry")) { confirming = build }
                            .buttonStyle(.borderedProminent).buttonBorderShape(.capsule)
                            .fixedSize()
                            .alert(textFor("watchConfirm"), isPresented: Binding(
                                get: { confirming == build }, set: { if !$0 { confirming = nil } })) {
                                Button(textFor("cancel"), role: .cancel) {}
                                Button(textFor("watchInstall")) { installWatch(build) }
                            } message: {
                                Text(textFor("watchInfo"))
                            }
                    }
                }
                .padding(.horizontal, 18).frame(minHeight: 58)
            }.cardSurface()
        }.padding(.horizontal, 26).padding(.top, 16).padding(.bottom, 32).frame(width: 466)
    }
}

extension View {
    func cardSurface() -> some View {
        background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 15))
            .overlay(RoundedRectangle(cornerRadius: 15).stroke(Color(nsColor: .separatorColor), lineWidth: 0.5))
    }
}

struct SettingsPanel: View {
    let canEdit: Bool
    let stopped: Bool
    let back, usb, edit, toggle, remove, update: () -> Void

    var updateEnabled = true
    var pet: (() -> Void)?

    private func row(_ icon: String, _ key: String, detail: Bool = true, _ action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 12) {
                Image(systemName: icon).font(.system(size: 17)).frame(width: 22)
                    .foregroundStyle(key == "uninstall" ? Color.red : Color.accentColor)
                Text(textFor(key)).font(.system(size: 15, weight: .medium))
                Spacer()
                if detail {
                    Image(systemName: "chevron.right").foregroundStyle(.secondary)
                }
            }.padding(.horizontal, 16).frame(minHeight: 42).contentShape(Rectangle())
        }.buttonStyle(.plain)
    }

    var body: some View {
        VStack(spacing: 12) {
            ZStack {
                HStack {
                    Button(action: back) {
                        Label(textFor("back"), systemImage: "chevron.left")
                    }.buttonStyle(.link).keyboardShortcut(.cancelAction)
                    Spacer()
                }
                Text(textFor("settings")).font(.system(size: 16, weight: .semibold))
            }
            VStack(spacing: 0) {
                if updateEnabled {
                    row("arrow.down.circle", "macUpdate", update)
                    Divider().padding(.leading, 49)
                }
                if let pet {
                    row("pawprint", "syncPet", pet)
                    Divider().padding(.leading, 49)
                }
                row("stopwatch", "watchSettings", usb)
                if canEdit {
                    Divider().padding(.leading, 49)
                    row("link", "dotSettings", edit)
                }
            }.cardSurface()
            VStack(spacing: 0) {
                row(stopped ? "play.circle" : "pause.circle", stopped ? "resume" : "stop", detail: false, toggle)
                Divider().padding(.leading, 49)
                row("trash", "uninstall", detail: false, remove).foregroundStyle(.red)
            }.cardSurface()
        }.padding(.horizontal, 26).padding(.top, 8).padding(.bottom, 22).frame(width: 466)
    }
}

struct Notice: View {
    let icon, title, message, action: String
    var destructive = false
    var cancel: (() -> Void)?
    var cancelLabel = "cancel"
    let perform: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 18) {
            HStack(spacing: 10) {
                Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 43, height: 43).accessibilityHidden(true)
                Text("Dot charm").font(.system(size: 21, weight: .semibold))
            }
            VStack(alignment: .leading, spacing: 17) {
                Label(textFor(title), systemImage: icon)
                    .font(.system(size: 17, weight: .semibold))
                Text(textFor(message)).foregroundStyle(.secondary).lineSpacing(4)
                    .fixedSize(horizontal: false, vertical: true)
            }
            .padding(20).frame(maxWidth: .infinity, minHeight: 138, alignment: .leading).cardSurface()
            HStack {
                if let cancel {
                    Button(textFor(cancelLabel), action: cancel).buttonStyle(.link).keyboardShortcut(.cancelAction)
                }
                Spacer()
                Button(textFor(action), action: perform).controlSize(.large)
                    .buttonStyle(.borderedProminent).tint(destructive ? .red : .accentColor)
            }
        }.padding(.horizontal, 26).padding(.top, 10).padding(.bottom, 22).frame(width: 466)
    }
}

struct PetSyncPanel: View {
    let state: PetSync
    let refresh, close, home, change: () -> Void

    @ViewBuilder var body: some View {
        switch state {
        case .confirm:
            Notice(icon: "pawprint", title: "syncPet", message: "syncFirst", action: "syncPet",
                   cancel: close, perform: refresh)
        case .checking:
            Notice(icon: "arrow.triangle.2.circlepath", title: "syncChecking", message: "syncChanges",
                   action: "back", perform: close)
        case .waiting:
            Notice(icon: "stopwatch", title: "syncWaiting", message: "syncWiFi", action: "syncHome",
                   cancel: change, cancelLabel: "syncPet", perform: home)
        case .done:
            Notice(icon: "checkmark.circle", title: "syncDone", message: "syncApplied", action: "syncClose", perform: close)
        case .same:
            Notice(icon: "checkmark.circle", title: "syncSame", message: "syncMatches", action: "back", perform: close)
        case .failed:
            Notice(icon: "exclamationmark.circle", title: "syncFailed", message: "syncKept", action: "again",
                   cancel: close, cancelLabel: "back", perform: refresh)
        }
    }
}

struct MacUpdatePanel: View {
    let panel: MacUpdates.Panel
    let version: String
    let close, install, retry: () -> Void

    private var title: String {
        switch panel {
        case .checking: return "checking"
        case .offer: return "macConfirm"
        case .installing: return "macInstalling"
        case .current: return "macCurrent"
        case .failed: return "macFailed"
        case .incompatible: return "macIncompatible"
        }
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 18) {
            HStack(spacing: 10) {
                Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 43, height: 43)
                    .accessibilityHidden(true)
                Text("Dot charm").font(.system(size: 21, weight: .semibold))
            }
            VStack(alignment: .leading, spacing: 13) {
                HStack {
                    if panel == .installing || panel == .checking {
                        ProgressView().controlSize(.small)
                    } else {
                        Image(systemName: panel == .current ? "checkmark.circle.fill" : "arrow.down.circle")
                    }
                    Text(textFor(title)).font(.system(size: 17, weight: .semibold))
                        .fixedSize(horizontal: false, vertical: true)
                }
                if case let .offer(next) = panel {
                    Text("\(version)  →  \(next)")
                    Text(textFor("macKeep")).foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                } else if panel == .current {
                    Text(textFor("macApp") + "  " + version).foregroundStyle(.secondary)
                }
            }.padding(20).frame(maxWidth: .infinity, minHeight: 138, alignment: .leading).cardSurface()
            if panel != .installing {
                HStack {
                    if case .offer = panel {
                        Button(textFor("cancel"), action: close).buttonStyle(.link).keyboardShortcut(.cancelAction)
                        Spacer()
                        Button(textFor("macRestart"), action: install).buttonStyle(.borderedProminent)
                    } else {
                        Button(textFor("back"), action: close).buttonStyle(.link).keyboardShortcut(.cancelAction)
                        Spacer()
                        if panel == .failed {
                            Button(textFor("again"), action: retry).buttonStyle(.borderedProminent)
                        }
                    }
                }.controlSize(.large)
            }
        }.padding(.horizontal, 26).padding(.top, 10).padding(.bottom, 22).frame(width: 466)
    }
}
