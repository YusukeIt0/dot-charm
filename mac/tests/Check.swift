import Foundation

@main
struct Check {
    static func main() throws {
        let base = URL(fileURLWithPath: CommandLine.arguments[1])
        let dirs = try FileManager.default.contentsOfDirectory(at: base, includingPropertiesForKeys: nil)
            .filter { $0.pathExtension == "lproj" }
        precondition(dirs.count == 9)
        for dir in dirs {
            let bytes = try Data(contentsOf: dir.appendingPathComponent("Localizable.strings"))
            let labels = try PropertyListDecoder().decode([String: String].self, from: bytes)
            var keys = Set(["network", "show", "stop", "quit", "help", "about"])
            for stage in Stage.allCases {
                keys.insert(stage.rawValue)
                keys.insert(stage.action)
            }
            precondition(Set(labels.keys) == keys && !labels.values.contains(""), dir.lastPathComponent)
        }
        let link = "https://login.tailscale.com/a/example"
        let event = try JSONDecoder().decode(Update.self, from: Data(
            #"{"state":"signin","link":"https://login.tailscale.com/a/example"}"#.utf8))
        precondition(event.browserURL?.absoluteString == link)
        precondition(Update(state: .permission, link: link).browserURL != nil)
        precondition(Update(state: .ready, link: link).browserURL == nil)
        for url in ["http://login.tailscale.com/", "file:///tmp/example", "https://example.org/",
                    "https://login.tailscale.com.example.org/", "https://user@login.tailscale.com/"] {
            precondition(Update(state: .signin, link: url).browserURL == nil)
        }
        print("All screen labels and browser destinations passed")
    }
}
