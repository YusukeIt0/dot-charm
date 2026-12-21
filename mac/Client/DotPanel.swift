import SwiftUI

struct DotPanel: View {
    @ObservedObject var form: DotForm
    @ObservedObject var session: DotSession
    let delivery: PetDelivery?
    let back: () -> Void
    @State private var recopied = false

    private func copyID(_ id: String) -> Bool {
        let board = NSPasteboard.general
        board.prepareForNewContents(with: .currentHostOnly)
        return board.setString(id, forType: .string)
    }

    private var tunnel: Bool { form.step == .tunnel }
    private var busy: Bool { form.step == .loading || form.step == .saving }

    private var guide: Text {
        guard tunnel else { return Text(textFor("dotKeyGuide")) }
        let instructions = textFor("dotIDGuide")
        // Keep the icon in the right place for each language, independent of font support.
        guard let icon = instructions.firstIndex(of: "⧉") else { return Text(instructions) }
        let before = String(instructions[..<icon])
        let after = String(instructions[instructions.index(after: icon)...])
        return Text("\(before)\(Image(systemName: "square.on.square"))\(after)")
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(spacing: 8) {
                Image(systemName: "key").foregroundStyle(Color.accentColor)
                    .accessibilityHidden(true)
                Text(textFor("nextDot")).font(.system(size: 15, weight: .semibold))
                Spacer()
                if form.step == .saved && session.status == .plugin {
                    if session.opened {
                        Button(textFor(recopied ? "dotCopied" : "dotRecopy")) {
                            recopied = form.copyTunnelID(copyID)
                        }.buttonStyle(.link)
                    } else {
                        Button(textFor("dotAdded"), action: session.request).buttonStyle(.link)
                    }
                } else if form.step.url != nil {
                    Button {
                        form.openPage { NSWorkspace.shared.open($0) }
                    } label: {
                        HStack(spacing: 3) {
                            Text(textFor("dotPlatform"))
                            Image(systemName: "arrow.up.right").accessibilityHidden(true)
                        }
                    }.buttonStyle(.link)
                }
            }
            switch form.step {
            case .loading, .saving:
                ProgressView().controlSize(.small)
            case .tunnel, .key:
                guide
                    .fixedSize(horizontal: false, vertical: true)
                HStack(spacing: 8) {
                    // Both fields are masked so a key pasted in the ID field is never exposed.
                    SecureField(textFor(tunnel ? "dotID" : "dotKey"), text: $form.input)
                        .textFieldStyle(.roundedBorder).controlSize(.large)
                        .id(form.step)
                    Button(textFor("dotPaste")) {
                        form.paste(NSPasteboard.general.string(forType: .string))
                    }.controlSize(.large)
                }
                if let issue = form.issue {
                    Text(textFor(issue)).foregroundStyle(.red)
                        .fixedSize(horizontal: false, vertical: true)
                }
            case .saved:
                HStack(alignment: .top, spacing: 7) {
                    switch session.status {
                    case .starting, .waiting: ProgressView().controlSize(.small)
                    case .confirmed where delivery == .waiting: ProgressView().controlSize(.small)
                    case .confirmed: Image(systemName: "checkmark.circle.fill").foregroundStyle(.green)
                    case .failed: Image(systemName: "exclamationmark.circle.fill").foregroundStyle(.orange)
                    case .idle: Image(systemName: "lock.fill")
                    default: EmptyView()
                    }
                    Text(textFor(session.status == .confirmed ? delivery?.message ?? session.status.rawValue : session.status.rawValue))
                        .lineSpacing(session.status == .plugin ? 4 : 0)
                        .fixedSize(horizontal: false, vertical: true)
                }
                // A Dot reply reaches this Mac even when the watch is offline.
                if session.status == .confirmed && delivery != .delivered {
                    DisclosureGroup {
                        Text(textFor("watchWiFiGuide"))
                            .lineSpacing(4).fixedSize(horizontal: false, vertical: true)
                            .padding(.top, 6)
                    } label: {
                        Text(textFor("watchWiFiTitle")).foregroundStyle(Color.accentColor)
                    }
                }
                if session.status == .plugin, let issue = form.issue {
                    Text(textFor(issue)).foregroundStyle(.red)
                        .fixedSize(horizontal: false, vertical: true)
                }
            case .locked:
                Text(textFor("dotReadError")).fixedSize(horizontal: false, vertical: true)
            }
        }
        .padding(18).frame(maxWidth: .infinity, minHeight: 86, alignment: .leading)
        .background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 13))
        .overlay(RoundedRectangle(cornerRadius: 13).stroke(Color(nsColor: .separatorColor), lineWidth: 0.5))
        HStack {
            if form.step != .saved || ![.waiting, .starting].contains(session.status) {
                Button(textFor("back")) {
                    if form.step == .saved && session.status.active && session.status != .confirmed {
                        session.back()
                    } else { form.back(back) }
                }.disabled(busy)
            }
            Spacer()
            switch form.step {
            case .tunnel, .key:
                Button(textFor(tunnel ? "dotNext" : "dotSave")) {
                    Task { await form.advance() }
                }
                .controlSize(.large).buttonStyle(.borderedProminent)
                .keyboardShortcut(.defaultAction)
                .disabled(form.input.isEmpty)
            case .locked:
                Button(textFor("again")) { Task { await form.open() } }
            case .saved:
                switch session.status {
                case .idle, .failed:
                    Button(textFor("dotEdit"), action: form.edit).buttonStyle(.link)
                    Button(textFor(session.status == .failed ? "again" : "nextDot")) {
                        Task { await form.connect() }
                    }
                    .buttonStyle(.borderedProminent).controlSize(.large).keyboardShortcut(.defaultAction)
                case .plugin:
                    if session.opened {
                        Button(textFor("dotOpen")) {
                            session.showPlugins { NSWorkspace.shared.open($0) }
                        }.buttonStyle(.link)
                        Button(textFor("dotNext"), action: session.request)
                            .buttonStyle(.borderedProminent).controlSize(.large)
                    } else {
                        Button(textFor("dotCopyOpen")) {
                            recopied = false
                            form.openPlugins(copy: copyID) { NSWorkspace.shared.open($0) }
                        }.buttonStyle(.borderedProminent).controlSize(.large)
                    }
                case .request, .enableVoice:
                    if session.status == .enableVoice && session.copied {
                        Button(textFor("nextDot")) {
                            session.stop()
                            Task { await form.connect() }
                        }.buttonStyle(.borderedProminent).controlSize(.large)
                    } else {
                        Button(textFor(session.copied ? "dotCopied" : "dotCopy")) {
                            session.copyRequest {
                                NSPasteboard.general.clearContents()
                                return NSPasteboard.general.setString(textFor("dotPrompt"), forType: .string)
                            }
                        }.buttonStyle(.borderedProminent).controlSize(.large)
                    }
                case .starting, .waiting, .confirmed:
                    Button(textFor(session.status == .confirmed ? "stop" : "cancel"), action: session.stop)
                }
            default:
                EmptyView()
            }
        }
    }
}
