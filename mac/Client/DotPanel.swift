import SwiftUI

struct DotPanel: View {
    @ObservedObject var form: DotForm
    let back: () -> Void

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
                if form.step.url != nil {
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
                Label(textFor("dotSaved"), systemImage: "lock.fill")
                    .fixedSize(horizontal: false, vertical: true)
            case .locked:
                Text(textFor("dotReadError")).fixedSize(horizontal: false, vertical: true)
            }
        }
        .padding(18).frame(maxWidth: .infinity, minHeight: 86, alignment: .leading)
        .background(Color(nsColor: .controlBackgroundColor), in: RoundedRectangle(cornerRadius: 13))
        .overlay(RoundedRectangle(cornerRadius: 13).stroke(Color(nsColor: .separatorColor), lineWidth: 0.5))
        HStack {
            Button(textFor("back")) { form.back(back) }.disabled(busy)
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
                Button(textFor("dotEdit"), action: form.edit)
            default:
                EmptyView()
            }
        }
    }
}
