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

    enum Guide { case start, first, second, manual }
    @State var instructions = Guide.start
    @State var pluginFinish = false
    private var entering: Bool { tunnel || form.step == .key }
    private var manual: Bool { instructions == .manual || (instructions == .start && !form.input.isEmpty) || form.issue == "dotSaveError" }
    private var introduction: Bool { entering && instructions == .start && !manual }
    private var title: String {
        if form.step == .key { return instructions == .second ? "chooseAccess" : "keyTitle" }
        return tunnel ? "idTitle" : "dotSettings"
    }

    private func steps(_ key: String, second: Bool = false) -> some View {
        let lines = textFor(key).components(separatedBy: "\n").dropFirst(second ? 3 : 0).prefix(3)
        return VStack(alignment: .leading, spacing: 7) {
            ForEach(Array(lines.enumerated()), id: \.offset) { index, line in
                HStack(alignment: .firstTextBaseline, spacing: 9) {
                    Text(verbatim: String(index + 1)).font(.caption.bold()).foregroundStyle(Color.accentColor)
                        .frame(width: 19, height: 19).background(Color.accentColor.opacity(0.1), in: Circle())
                    if let icon = line.firstIndex(of: "⧉") {
                        Text("\(line[..<icon])\(Image(systemName: "square.on.square"))\(line[line.index(after: icon)...])")
                    } else { Text(line) }
                }.fixedSize(horizontal: false, vertical: true)
            }
        }
    }

    private func openPage() {
        form.openPage { NSWorkspace.shared.open($0) }
        if form.issue == nil { instructions = .first }
    }

    @ViewBuilder private var field: some View {
        if manual {
            HStack(spacing: 8) {
                SecureField(textFor(tunnel ? "dotID" : "dotKey"), text: $form.input)
                    .textFieldStyle(.roundedBorder).controlSize(.large).id(form.step)
                Button(textFor("dotPaste")) { form.paste(NSPasteboard.general.string(forType: .string)) }
            }
        } else if introduction {
            Text(textFor(tunnel ? "idIntro" : "keyIntro")).lineSpacing(4)
                .fixedSize(horizontal: false, vertical: true)
        } else {
            steps(tunnel ? "dotIDGuide" : "dotKeyGuide", second: instructions == .second)
        }
        if let issue = form.issue {
            Text(textFor(issue)).foregroundStyle(.red).fixedSize(horizontal: false, vertical: true)
        }
    }

    private func advance() {
        if introduction { openPage(); return }
        if !manual && !tunnel && instructions == .first { instructions = .second; return }
        if !manual {
            form.paste(NSPasteboard.general.string(forType: .string))
            guard form.issue == nil else { return }
        }
        let step = form.step
        Task {
            guard form.step == step else { return }
            await form.advance()
        }
    }

    private var nextLabel: String {
        if introduction { return "dotPlatform" }
        if manual { return tunnel ? "dotNext" : "dotSave" }
        if tunnel { return "pasteID" }
        return instructions == .first ? "dotNext" : "pasteKey"
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(spacing: 8) {
                Image(systemName: tunnel ? "link" : form.step == .key ? "key" : "bubble.left.and.bubble.right").foregroundStyle(Color.accentColor)
                    .accessibilityHidden(true)
                Text(textFor(title)).font(.system(size: 15, weight: .semibold))
                Spacer()
                if form.step == .saved && session.status == .plugin {
                    if session.opened {
                        Button(textFor(recopied ? "dotCopied" : "dotRecopy")) {
                            recopied = form.copyTunnelID(copyID)
                        }.buttonStyle(.link)
                    } else {
                        Button(textFor("dotAdded"), action: session.request).buttonStyle(.link)
                    }
                } else if introduction {
                    Button(textFor(tunnel ? "ownID" : "ownKey")) { instructions = .manual }.buttonStyle(.link)
                } else if form.step.url != nil {
                    Button {
                        openPage()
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
                field
            case .saved:
                HStack(alignment: .top, spacing: 7) {
                    switch session.status {
                    case .starting, .waiting: ProgressView().controlSize(.small)
                    case .confirmed where delivery == .waiting: ProgressView().controlSize(.small)
                    case .confirmed: Image(systemName: "checkmark.circle.fill").foregroundStyle(.green)
                    case .failed, .keyRejected: Image(systemName: "exclamationmark.circle.fill").foregroundStyle(.orange)
                    case .idle: Image(systemName: "lock.fill")
                    default: EmptyView()
                    }
                    if session.status == .plugin {
                        if session.opened { steps("dotPlugin", second: pluginFinish) }
                        else { Text(textFor("pluginIntro")).lineSpacing(4).fixedSize(horizontal: false, vertical: true) }
                    } else {
                        Text(textFor(session.status == .confirmed ? delivery?.message ?? session.status.rawValue : session.status.rawValue))
                            .fixedSize(horizontal: false, vertical: true)
                    }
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
        .onChange(of: form.step) { _, _ in instructions = .start }
        .onChange(of: session.opened) { _, _ in pluginFinish = false }
        .padding(18).frame(maxWidth: .infinity, minHeight: 138, alignment: .leading)
        .background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 13))
        .overlay(RoundedRectangle(cornerRadius: 13).stroke(Color(nsColor: .separatorColor), lineWidth: 0.5))
        HStack {
            if form.step != .saved || ![.waiting, .starting].contains(session.status) {
                Button(textFor("back")) {
                    if entering && instructions != .start {
                        instructions = instructions == .second ? .first : .start
                        form.input = ""
                    } else if form.step == .saved && session.status == .plugin && pluginFinish {
                        pluginFinish = false
                    } else if form.step == .saved && session.status.active && session.status != .confirmed {
                        session.back()
                    } else if session.status == .confirmed {
                        form.clear()
                        back()
                    } else { form.back(back) }
                }.buttonStyle(.link).disabled(busy)
            }
            Spacer()
            switch form.step {
            case .tunnel, .key:
                Button(textFor(nextLabel), action: advance)
                    .controlSize(.large).buttonStyle(.borderedProminent)
                    .disabled(manual && form.input.isEmpty)
            case .locked:
                Button(textFor("again")) { Task { await form.open() } }
            case .saved:
                switch session.status {
                case .keyRejected:
                    Button(textFor("replaceKey")) { form.edit(keyOnly: true) }
                        .controlSize(.large).buttonStyle(.borderedProminent)
                case .idle, .failed:
                    Button(textFor("dotEdit")) { form.edit() }.buttonStyle(.link)
                    Button(textFor(session.status == .failed ? "again" : "nextDot")) {
                        Task { await form.connect() }
                    }
                    .buttonStyle(.borderedProminent).controlSize(.large).keyboardShortcut(.defaultAction)
                case .plugin:
                    if session.opened {
                        Button(textFor("dotOpen")) {
                            session.showPlugins { NSWorkspace.shared.open($0) }
                        }.buttonStyle(.link)
                        Button(textFor("dotNext")) {
                            if pluginFinish { session.request() } else { pluginFinish = true }
                        }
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
                                NSPasteboard.general.prepareForNewContents(with: .currentHostOnly)
                                return NSPasteboard.general.setString(textFor("dotPrompt"), forType: .string)
                            }
                        }.buttonStyle(.borderedProminent).controlSize(.large)
                    }
                case .starting, .waiting, .confirmed:
                    Button(textFor("cancel")) { session.stop(); back() }
                }
            default:
                EmptyView()
            }
        }
    }
}
