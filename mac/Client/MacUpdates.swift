import Foundation
import Combine
import Sparkle

// Sparkle owns the signed feed, download, atomic replacement and relaunch.
// Only the explicit action on the offer may authorize an installation.
@MainActor
final class MacUpdates: NSObject, ObservableObject, SPUUserDriver, SPUUpdaterDelegate {
    enum Panel: Equatable {
        case checking, offer(String), installing, current, incompatible, failed
    }

    @Published private(set) var panel: Panel?
    @Published private(set) var available = false
    private var updater: SPUUpdater?
    private var decision: ((SPUUserUpdateChoice) -> Void)?
    private var queued = false
    var configured: Bool { updater != nil }
    let version = Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "—"

    func start() {
        guard updater == nil,
              let key = Bundle.main.object(forInfoDictionaryKey: "SUPublicEDKey") as? String,
              Data(base64Encoded: key)?.count == 32 else { return }
        let engine = SPUUpdater(hostBundle: .main, applicationBundle: .main, userDriver: self, delegate: self)
        do {
            try engine.start()
            updater = engine
        } catch { return }
    }

    func check() {
        guard panel == nil else { return }
        guard let updater else { panel = .failed; return }
        panel = .checking
        // A manual check during a scheduled one must still receive a reply.
        queued = updater.sessionInProgress
        if !queued { updater.checkForUpdates() }
    }

    func close() {
        guard panel != .installing else { return }
        queued = false
        panel = nil
        finish(.dismiss)
    }

    func install() {
        guard case .offer = panel, decision != nil else { return }
        panel = .installing
        finish(.install)
    }

    private func finish(_ choice: SPUUserUpdateChoice) {
        let reply = decision
        decision = nil
        reply?(choice)
    }

    func updater(_ updater: SPUUpdater, didFinishUpdateCycleFor check: SPUUpdateCheck, error: Error?) {
        if queued {
            queued = false
            guard panel == .checking else { return }
            Task { @MainActor [weak self] in
                guard let self, self.panel == .checking else { return }
                if updater.canCheckForUpdates { updater.checkForUpdates() }
                else { self.failed() }
            }
        } else if panel == .checking || panel == .installing && error != nil {
            failed()
        } else if error != nil {
            available = false
        }
    }

    private func failed() {
        available = false
        if panel != nil { panel = .failed }
        finish(.dismiss)
    }

    func showUpdateFound(with item: SUAppcastItem, state: SPUUserUpdateState,
                         reply: @escaping (SPUUserUpdateChoice) -> Void) {
        guard item.signingValidationStatus == .succeeded, !item.isInformationOnlyUpdate,
              item.installationType == "application", let scheme = item.fileURL?.scheme,
              let feed = Bundle.main.object(forInfoDictionaryKey: "SUFeedURL") as? String,
              scheme == URL(string: feed)?.scheme,
              let installed = Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String,
              let build = UInt(installed), let next = UInt(item.versionString), next > build else {
            available = false
            if state.userInitiated && !queued && panel == .checking { panel = .failed }
            reply(.dismiss)
            return
        }
        available = true
        guard state.userInitiated, !queued, panel == .checking else { reply(.dismiss); return }
        decision = reply
        panel = .offer(item.displayVersionString)
    }

    func showUpdateNotFoundWithError(_ error: Error, acknowledgement: @escaping () -> Void) {
        available = false
        if panel == .checking && !queued {
            let reason = (error as NSError).userInfo[SPUNoUpdateFoundReasonKey] as? NSNumber
            switch reason.flatMap({ SPUNoUpdateFoundReason(rawValue: $0.int32Value) }) {
            case .onLatestVersion, .onNewerThanLatestVersion: panel = .current
            case .systemIsTooNew, .systemIsTooOld, .hardwareDoesNotSupportARM64: panel = .incompatible
            default: panel = .failed
            }
        }
        acknowledgement()
    }

    func showUpdaterError(_ error: Error, acknowledgement: @escaping () -> Void) {
        if !queued { failed() }
        acknowledgement()
    }

    func showReady(toInstallAndRelaunch reply: @escaping (SPUUserUpdateChoice) -> Void) {
        reply(panel == .installing ? .install : .dismiss)
    }

    func show(_ request: SPUUpdatePermissionRequest, reply: @escaping (SUUpdatePermissionResponse) -> Void) {
        reply(SUUpdatePermissionResponse(automaticUpdateChecks: true, sendSystemProfile: false))
    }

    func updater(_ updater: SPUUpdater, shouldDownloadReleaseNotesForUpdate item: SUAppcastItem) -> Bool { false }
    func showUserInitiatedUpdateCheck(cancellation: @escaping () -> Void) {}
    func showUpdateReleaseNotes(with downloadData: SPUDownloadData) {}
    func showUpdateReleaseNotesFailedToDownloadWithError(_ error: Error) {}
    func showDownloadInitiated(cancellation: @escaping () -> Void) {}
    func showDownloadDidReceiveExpectedContentLength(_ length: UInt64) {}
    func showDownloadDidReceiveData(ofLength length: UInt64) {}
    func showDownloadDidStartExtractingUpdate() {}
    func showExtractionReceivedProgress(_ progress: Double) {}
    func showInstallingUpdate(withApplicationTerminated terminated: Bool,
                              retryTerminatingApplication: @escaping () -> Void) {}
    func showUpdateInstalledAndRelaunched(_ relaunched: Bool, acknowledgement: @escaping () -> Void) {
        acknowledgement()
    }
    func dismissUpdateInstallation() {}
}
