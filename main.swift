// Bazuca Battery — menu bar icon to limit how far the battery charges (bclm / SMC key BCLM, Intel Macs only).
import Cocoa
import IOKit.ps

let helper = "/Library/PrivilegedHelperTools/bclm"

struct Preset { let title: String; let note: String; let limit: Int }
let presets = [
    Preset(title: "Server — 60%", note: "Always plugged in (recommended)", limit: 60),
    Preset(title: "Balanced — 80%", note: "Mixed use, plugged in and on battery", limit: 80),
    Preset(title: "Full charge — 100%", note: "Only before unplugging", limit: 100),
]

@discardableResult
func run(_ path: String, _ args: [String]) -> (Int32, String) {
    let p = Process(); let pipe = Pipe()
    p.executableURL = URL(fileURLWithPath: path); p.arguments = args
    p.standardOutput = pipe; p.standardError = pipe
    do { try p.run() } catch { return (-1, "\(error)") }
    let out = String(data: pipe.fileHandleForReading.readDataToEndOfFile(), encoding: .utf8) ?? ""
    p.waitUntilExit()
    return (p.terminationStatus, out.trimmingCharacters(in: .whitespacesAndNewlines))
}

func readLimit() -> Int? {
    guard FileManager.default.isExecutableFile(atPath: helper) else { return nil }
    let (code, out) = run(helper, ["read"])
    return code == 0 ? Int(out) : nil
}

func setLimit(_ v: Int) -> Bool {
    // The sudoers rule allows exactly "bclm write 60|80|100" without a password.
    if run("/usr/bin/sudo", ["-n", helper, "write", String(v)]).0 == 0 { return true }
    // First time (or the rule is missing): run the bundled install.sh with the administrator password.
    guard let install = Bundle.main.path(forResource: "install", ofType: "sh") else { return false }
    let script = "do shell script \"BATTERY_USER=\(NSUserName()) /bin/zsh '\(install)' \(v)\" with administrator privileges"
    let (code, out) = run("/usr/bin/osascript", ["-e", script])
    if code != 0 { FileHandle.standardError.write((out + "\n").data(using: .utf8)!) }
    return code == 0
}

struct Battery { var percent = 0; var onAC = false; var charging = false; var health: Int?; var cycles: Int? }

func readBattery() -> Battery {
    var b = Battery()
    let info = IOPSCopyPowerSourcesInfo().takeRetainedValue()
    let list = IOPSCopyPowerSourcesList(info).takeRetainedValue() as [CFTypeRef]
    for ps in list {
        guard let d = IOPSGetPowerSourceDescription(info, ps)?.takeUnretainedValue() as? [String: Any] else { continue }
        b.percent = d[kIOPSCurrentCapacityKey] as? Int ?? 0
        b.onAC = (d[kIOPSPowerSourceStateKey] as? String) == kIOPSACPowerValue
        b.charging = d[kIOPSIsChargingKey] as? Bool ?? false
    }
    let svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("AppleSmartBattery"))
    if svc != 0 {
        func prop(_ k: String) -> Int? { IORegistryEntryCreateCFProperty(svc, k as CFString, nil, 0)?.takeRetainedValue() as? Int }
        if let max = prop("AppleRawMaxCapacity") ?? prop("MaxCapacity"), let design = prop("DesignCapacity"), design > 0 {
            b.health = Int((Double(max) / Double(design) * 100).rounded())
        }
        b.cycles = prop("CycleCount")
        IOObjectRelease(svc)
    }
    return b
}

/// The leaf of the app icon, for the menu bar (template, so it follows light and dark menu bars).
/// Same drawing as battery.icns: a leaf tilted 45° with a curved midrib cut out and a stem.
let leafIcon: NSImage = {
    let img = NSImage(size: NSSize(width: 18, height: 18), flipped: true) { _ in
        let t = NSAffineTransform()
        t.translateX(by: 9.7, yBy: 9)
        t.rotate(byDegrees: 45)
        t.scale(by: 0.0337)
        t.concat()
        NSColor.black.set()
        let leaf = NSBezierPath()
        leaf.move(to: NSPoint(x: 0, y: -262))
        leaf.curve(to: NSPoint(x: 152, y: 62), controlPoint1: NSPoint(x: 115, y: -205), controlPoint2: NSPoint(x: 200, y: -70))
        leaf.curve(to: NSPoint(x: 0, y: 196), controlPoint1: NSPoint(x: 115, y: 160), controlPoint2: NSPoint(x: 40, y: 196))
        leaf.curve(to: NSPoint(x: -152, y: 62), controlPoint1: NSPoint(x: -40, y: 196), controlPoint2: NSPoint(x: -115, y: 160))
        leaf.curve(to: NSPoint(x: 0, y: -262), controlPoint1: NSPoint(x: -200, y: -70), controlPoint2: NSPoint(x: -115, y: -205))
        leaf.fill()
        let midrib = NSBezierPath()
        midrib.move(to: NSPoint(x: 0, y: 128))
        midrib.curve(to: NSPoint(x: 0, y: -178), controlPoint1: NSPoint(x: 9.3, y: 29.3), controlPoint2: NSPoint(x: 9.3, y: -72.7))
        midrib.lineWidth = 26
        midrib.lineCapStyle = .round
        NSGraphicsContext.current?.compositingOperation = .clear
        midrib.stroke()
        NSGraphicsContext.current?.compositingOperation = .sourceOver
        let stem = NSBezierPath()
        stem.move(to: NSPoint(x: 0, y: 170))
        stem.curve(to: NSPoint(x: -30, y: 292), controlPoint1: NSPoint(x: 1.3, y: 216.7), controlPoint2: NSPoint(x: -8.7, y: 257.3))
        stem.lineWidth = 36
        stem.lineCapStyle = .round
        stem.stroke()
        return true
    }
    img.isTemplate = true
    img.accessibilityDescription = "Bazuca Battery"
    return img
}()

final class App: NSObject, NSApplicationDelegate, NSMenuDelegate {
    let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
    let menu = NSMenu()
    var limit: Int?

    /// No timer: the limit only changes from this menu, so the icon is refreshed when the menu opens
    /// and when the power source changes (plugged in or out).
    func applicationDidFinishLaunching(_ n: Notification) {
        menu.delegate = self
        item.menu = menu
        refresh()
        let ctx = Unmanaged.passUnretained(self).toOpaque()
        if let src = IOPSNotificationCreateRunLoopSource({ c in
            Unmanaged<App>.fromOpaque(c!).takeUnretainedValue().refresh()
        }, ctx)?.takeRetainedValue() {
            CFRunLoopAddSource(CFRunLoopGetMain(), src, .defaultMode)
        }
    }

    /// Opening Bazuca Battery while it runs (Finder, Spotlight, Launchpad) opens its menu.
    func applicationShouldHandleReopen(_: NSApplication, hasVisibleWindows _: Bool) -> Bool {
        item.button?.performClick(nil)
        return false
    }

    func menuWillOpen(_ m: NSMenu) { refresh() }

    func refresh() {
        limit = readLimit()
        let b = readBattery()

        // Leaf = a limit is on; bolt = full charge (stays visible so it isn't forgotten).
        let full = (limit ?? 100) >= 100
        let img = full ? NSImage(systemSymbolName: "bolt.fill", accessibilityDescription: "Bazuca Battery") : leafIcon
        img?.isTemplate = true
        item.button?.image = img
        item.button?.toolTip = "Battery \(b.percent)% · limit \(limit.map { "\($0)%" } ?? "?")"

        menu.removeAllItems()
        let state: String
        if !b.onAC { state = "on battery" }
        else if b.charging { state = "charging" }
        else if let l = limit, l < 100, b.percent >= l - 5 { state = "paused (limit)" }
        else { state = "plugged in" }
        info("Battery \(b.percent)% — \(state)")
        if let h = b.health { info("Health \(h)%" + (b.cycles.map { " · \($0) cycles" } ?? "")) }
        if let l = limit, b.onAC, b.percent > l + 5 {
            info("Above the limit: unplug until \(l)%")
        }
        menu.addItem(.separator())

        for (i, p) in presets.enumerated() {
            let mi = NSMenuItem(title: p.title, action: #selector(pick(_:)), keyEquivalent: "")
            mi.target = self; mi.tag = i
            mi.state = limit == p.limit ? .on : .off
            mi.toolTip = p.note
            menu.addItem(mi)
        }
        if let l = limit, !presets.contains(where: { $0.limit == l }) { info("Current limit: \(l)%") }
        if !FileManager.default.fileExists(atPath: helper) { info("Pick an option to install (asks for your password once)") }
        else if limit == nil { info("Could not read the limit") }

        menu.addItem(.separator())
        let quit = NSMenuItem(title: "Quit Bazuca Battery", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        menu.addItem(quit)
    }

    func info(_ s: String) {
        let mi = NSMenuItem(title: s, action: nil, keyEquivalent: "")
        mi.isEnabled = false
        menu.addItem(mi)
    }

    @objc func pick(_ sender: NSMenuItem) {
        let p = presets[sender.tag]
        if !setLimit(p.limit) {
            let a = NSAlert()
            a.messageText = "Couldn't change the limit"
            a.informativeText = "The installation was cancelled or failed. See ~/Library/Logs/battery.log."
            a.runModal()
        }
        refresh()
    }
}

let app = NSApplication.shared
app.setActivationPolicy(.accessory)
let delegate = App()
app.delegate = delegate
app.run()
