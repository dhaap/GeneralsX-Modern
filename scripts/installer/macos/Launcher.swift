// GeneralsX Modern for macOS: finds the player's Zero Hour, makes a private copy of it once, then starts the game.
// The original folder is only read. Test hooks: GXM_HOME (instead of the home folder), GXM_AUTO=1 (set up and play without clicks),
// GXM_SOURCE (game folder), GXM_NOPLAY=1 (stop before the start), GXM_SHOT=<png> (save a picture of the window and quit).
import AppKit
import SwiftUI
import UniformTypeIdentifiers

let env = ProcessInfo.processInfo.environment
let fm = FileManager.default
let home = URL(fileURLWithPath: env["GXM_HOME"] ?? NSHomeDirectory())
let support = home.appendingPathComponent("Library/Application Support/GeneralsX Modern")
let gameDir = support.appendingPathComponent("Game")
let readyMark = support.appendingPathComponent("installed.txt")
let logFile = home.appendingPathComponent("Library/Logs/GeneralsX Modern.log")
let res = Bundle.main.resourceURL!

struct Found { let zh: URL; let base: URL? }	// base: the original Generals, nil when it is inside the Zero Hour folder

enum Finder2 {
	static func child(_ dir: URL, _ name: String) -> URL? {	// file names differ in case between releases
		(try? fm.contentsOfDirectory(at: dir, includingPropertiesForKeys: nil))?.first { $0.lastPathComponent.lowercased() == name.lowercased() }
	}
	static func has(_ dir: URL, _ names: [String]) -> Bool {
		let l = Set(((try? fm.contentsOfDirectory(atPath: dir.path)) ?? []).map { $0.lowercased() })
		return names.allSatisfy { l.contains($0.lowercased()) }
	}
	static func isZeroHour(_ d: URL) -> Bool { has(d, ["INIZH.big", "W3DZH.big", "TexturesZH.big"]) }
	static func isGenerals(_ d: URL) -> Bool { has(d, ["INI.big", "W3D.big", "Textures.big"]) }

	/// The folder itself, or one up to two levels below it (people pick the parent folder)
	static func check(_ picked: URL) -> Found? {
		var level = [picked]
		for _ in 0..<3 {
			for d in level where isZeroHour(d) { return Found(zh: d, base: baseFor(d)) }
			level = level.flatMap { ((try? fm.contentsOfDirectory(at: $0, includingPropertiesForKeys: [.isDirectoryKey], options: .skipsHiddenFiles)) ?? [])
				.filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true } }
			if level.count > 400 { break }
		}
		return nil
	}
	static func baseFor(_ zh: URL) -> URL? {
		if let inner = child(zh, "ZH_Generals"), isGenerals(inner) { return nil }
		let up = zh.deletingLastPathComponent()
		return ((try? fm.contentsOfDirectory(at: up, includingPropertiesForKeys: nil)) ?? []).first { isGenerals($0) }
	}
	static func complete(_ f: Found) -> Bool { f.base != nil || child(f.zh, "ZH_Generals").map(isGenerals) == true || isGenerals(f.zh) }

	/// Spotlight knows every indexed disk, so this also finds copies made from a PC, and CrossOver or Wine bottles
	static func search() -> Found? {
		if let s = env["GXM_SOURCE"] { return check(URL(fileURLWithPath: s)) }
		var dirs = ["GeneralsX/GeneralsZH", "GeneralsX/GeneralsMD"].map { home.appendingPathComponent($0) }
		let p = Process(), out = Pipe()
		p.executableURL = URL(fileURLWithPath: "/usr/bin/mdfind"); p.arguments = ["kMDItemFSName == 'INIZH.big'c"]; p.standardOutput = out; p.standardError = FileHandle.nullDevice
		if (try? p.run()) != nil {
			DispatchQueue.global().asyncAfter(deadline: .now() + 6) { if p.isRunning { p.terminate() } }
			let text = String(decoding: out.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self)
			dirs += text.split(separator: "\n").map { URL(fileURLWithPath: String($0)).deletingLastPathComponent() }
		}
		let all = dirs.filter { !$0.path.hasPrefix(support.path) && !$0.path.contains("/.Trash/") && isZeroHour($0) }.map { Found(zh: $0, base: baseFor($0)) }
		return all.first(where: complete) ?? all.first
	}
}

enum SetupError: LocalizedError {
	case space(Int64)
	var errorDescription: String? { if case .space(let n) = self { return "Not enough free space. The copy needs \(ByteCountFormatter.string(fromByteCount: n, countStyle: .file))." }; return nil }
}

enum Installer {
	/// Game data only: no Windows programs, logs or our own files
	static func files(_ f: Found) -> [(URL, String)] {
		var list: [(URL, String)] = []
		func big(_ d: URL, _ to: String) {
			for u in (try? fm.contentsOfDirectory(at: d, includingPropertiesForKeys: nil)) ?? [] where u.pathExtension.lowercased() == "big" && u.lastPathComponent.lowercased() != "generalsx.big" {
				list.append((u, to + u.lastPathComponent))
			}
			if let data = Finder2.child(d, "Data"), let e = fm.enumerator(at: data, includingPropertiesForKeys: [.isRegularFileKey]) {
				let root = data.standardizedFileURL.path
				for case let u as URL in e where (try? u.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true {
					list.append((u, to + "Data" + u.standardizedFileURL.path.dropFirst(root.count)))
				}
			}
		}
		big(f.zh, "")
		if let b = f.base ?? Finder2.child(f.zh, "ZH_Generals") { big(b, "ZH_Generals/") }
		return list
	}
	static func run(_ f: Found, progress: @escaping (Double) -> Void) throws {
		let list = files(f).map { ($0.0, $0.1, Int64((try? $0.0.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0)) }
		let total = max(1, list.reduce(0) { $0 + $1.2 })
		try? fm.removeItem(at: readyMark)
		try fm.createDirectory(at: gameDir, withIntermediateDirectories: true)
		// a copy on the same APFS disk shares its blocks with the original and takes no space
		let v = { (u: URL) in try? u.resourceValues(forKeys: [.volumeIdentifierKey]).volumeIdentifier as? NSObject }
		if v(f.zh) != v(support), let free = try? support.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]).volumeAvailableCapacityForImportantUsage, free < total + 1_000_000_000 { throw SetupError.space(total + 1_000_000_000) }
		var done: Int64 = 0
		for (from, to, size) in list {
			let target = gameDir.appendingPathComponent(to)
			try fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
			if fm.fileExists(atPath: target.path) { try fm.removeItem(at: target) }
			try fm.copyItem(at: from, to: target)
			done += size; progress(Double(done) / Double(total))
		}
		try writeOptions()
		try "source \(f.zh.path)\n".write(to: readyMark, atomically: true, encoding: .utf8)
	}
	/// Turns the modern graphics on once. Lines the player already has are kept.
	static func writeOptions() throws {
		let dir = home.appendingPathComponent("Library/Application Support/GeneralsX/GeneralsZH"), file = dir.appendingPathComponent("Options.ini")
		try fm.createDirectory(at: dir, withIntermediateDirectories: true)
		let old = (try? String(contentsOf: file, encoding: .utf8)) ?? (try? String(contentsOf: file, encoding: .isoLatin1)) ?? ""
		let have = Set(old.split(whereSeparator: \.isNewline).map { $0.split(separator: "=")[0].trimmingCharacters(in: .whitespaces) })
		var add = try String(contentsOf: res.appendingPathComponent("modern-options.ini"), encoding: .utf8)
		if old.isEmpty {
			add = try String(contentsOf: res.appendingPathComponent("new-player-options.ini"), encoding: .utf8) + add
			let s = NSScreen.main?.frame.size ?? NSSize(width: 1440, height: 900)
			add += "Resolution = \(Int(s.width)) \(Int(s.height))\n"
		} else if !fm.fileExists(atPath: dir.appendingPathComponent("Options.before-modern.ini").path) {
			try old.write(to: dir.appendingPathComponent("Options.before-modern.ini"), atomically: true, encoding: .utf8)
		}
		let new = add.split(whereSeparator: \.isNewline).filter { !have.contains($0.split(separator: "=")[0].trimmingCharacters(in: .whitespaces)) }
		if !new.isEmpty { try (old + (old.isEmpty || old.hasSuffix("\n") ? "" : "\n") + new.joined(separator: "\n") + "\n").write(to: file, atomically: true, encoding: .utf8) }
	}
}

@MainActor final class Model: ObservableObject {
	enum Step { case searching, missing, needsBase, copying, ready, playing }
	@Published var step = Step.searching
	@Published var progress = 0.0
	@Published var note: String?
	@AppStorage("windowed") var windowed = false
	private var zh: Found?

	init() {
		if fm.fileExists(atPath: readyMark.path), Finder2.isZeroHour(gameDir) { step = .ready; auto() } else { search() }
	}
	func auto() { if env["GXM_AUTO"] == "1" { if env["GXM_NOPLAY"] == "1" { NSApp.terminate(nil) } else { play() } } }
	func search() {
		step = .searching
		Task.detached { let f = Finder2.search(); await MainActor.run { self.use(f, picked: false) } }
	}
	func use(_ f: Found?, picked: Bool) {
		guard let f else { step = .missing; note = picked ? "Zero Hour was not in that folder. Look for the folder that has INIZH.big in it." : nil; return }
		guard Finder2.complete(f) else { zh = f; step = .needsBase; return }
		note = nil; progress = 0; step = .copying
		Task.detached {
			do {
				try Installer.run(f) { p in Task { @MainActor in self.progress = p } }
				await MainActor.run { self.step = .ready; self.auto() }
			} catch { await MainActor.run { self.step = .missing; self.note = error.localizedDescription } }
		}
	}
	func pick() {
		let p = NSOpenPanel(); p.canChooseDirectories = true; p.canChooseFiles = false; p.prompt = "Use This Folder"
		p.message = step == .needsBase ? "Choose the folder of the original Generals" : "Choose your Zero Hour folder"
		if p.runModal() == .OK, let u = p.url { took(u) }
	}
	func took(_ u: URL) {
		if step == .needsBase, let z = zh {
			if Finder2.isGenerals(u) { use(Found(zh: z.zh, base: u), picked: true) } else { note = "Generals was not in that folder. Look for the folder that has INI.big in it." }
		} else { use(Finder2.check(u), picked: true) }
	}
	/// The first start can take most of a minute: keep this window until the game has one of its own
	private func waitForGame() {
		DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) {
			guard self.step == .playing else { return }
			let all = CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as? [[String: Any]] ?? []
			let up = all.contains { ($0[kCGWindowOwnerName as String] as? String) == "GeneralsXZH" && (($0[kCGWindowBounds as String] as? [String: Double])?["Width"] ?? 0) > 400 }
			if up { NSApp.windows.first?.orderOut(nil); NSApp.setActivationPolicy(.accessory) } else { self.waitForGame() }
		}
	}
	func play() {
		step = .playing; note = nil
		let p = Process(); p.executableURL = res.appendingPathComponent("run-game.sh"); p.arguments = windowed || env["GXM_WINDOWED"] == "1" ? ["-win"] : []
		var e = env; e["CNC_GENERALS_ZH_PATH"] = gameDir.path; e["CNC_GENERALS_PATH"] = gameDir.appendingPathComponent("ZH_Generals").path; e["HOME"] = home.path; p.environment = e
		try? fm.createDirectory(at: logFile.deletingLastPathComponent(), withIntermediateDirectories: true)
		fm.createFile(atPath: logFile.path, contents: nil)
		if let h = try? FileHandle(forWritingTo: logFile) { p.standardOutput = h; p.standardError = h }
		p.terminationHandler = { q in Task { @MainActor in
			if q.terminationStatus == 0 { NSApp.terminate(nil); return }
			self.step = .ready; self.note = "The game stopped unexpectedly. Details are in the log."
			NSApp.setActivationPolicy(.regular); NSApp.windows.first?.makeKeyAndOrderFront(nil); NSApp.activate()
		} }
		do { try p.run() } catch { step = .ready; note = error.localizedDescription; return }
		waitForGame()
	}
}

struct MenuButton: ButtonStyle {
	@State private var over = false
	func makeBody(configuration c: Configuration) -> some View {
		c.label.font(.custom("Arial", size: 19)).textCase(.uppercase).foregroundStyle(over ? Color(red: 0.76, green: 1, blue: 0.13) : .white)
			.frame(width: 300, height: 42).background(over ? Color(red: 0.17, green: 0.17, blue: 0.58).opacity(c.isPressed ? 1 : 0.85) : .black.opacity(0.62)).onHover { over = $0 }
	}
}

struct Main: View {
	@ObservedObject var m: Model
	var body: some View {
		VStack(spacing: 14) {
			if let i = NSImage(contentsOf: res.appendingPathComponent("logo.png")) { Image(nsImage: i).resizable().scaledToFit().frame(width: 430) }
			Spacer()
			if let n = m.note { Text(n).multilineTextAlignment(.center).frame(maxWidth: 480) }
			switch m.step {
			case .searching: ProgressView().controlSize(.small); Text("Looking for Zero Hour on this Mac…")
			case .missing:
				if m.note == nil { Text("Zero Hour was not found on this Mac. Choose your game folder, or drop it here. It can be a copy from a PC.").multilineTextAlignment(.center).frame(maxWidth: 480) }
				Button("Choose folder") { m.pick() }.buttonStyle(MenuButton())
				Button("Search again") { m.search() }.buttonStyle(MenuButton())
			case .needsBase:
				if m.note == nil { Text("Zero Hour was found, but it also needs the files of the original Generals.").multilineTextAlignment(.center).frame(maxWidth: 480) }
				Button("Choose Generals folder") { m.pick() }.buttonStyle(MenuButton())
			case .copying: Text("Setting up. Your original game is not changed."); ProgressView(value: m.progress).frame(width: 300).tint(.white)
			case .ready:
				Button("Play") { m.play() }.buttonStyle(MenuButton()).keyboardShortcut(.defaultAction)
				HStack(spacing: 22) {
					Toggle("Play in a window", isOn: $m.windowed)
					if m.note != nil { Button("Show log") { NSWorkspace.shared.activateFileViewerSelecting([logFile]) }.buttonStyle(.link) }
				}
			case .playing: ProgressView().controlSize(.small); Text("Starting… The first start can take a minute.")
			}
			Spacer().frame(height: 6)
			Text("F9 switches between classic and modern graphics").font(.system(size: 11)).opacity(0.7)
		}
		.foregroundStyle(.white).padding(28).frame(width: 720, height: 420)
		.background { ZStack { if let i = NSImage(contentsOf: res.appendingPathComponent("background.jpg")) { Image(nsImage: i).resizable().scaledToFill() }; Color.black.opacity(0.45) }.ignoresSafeArea() }
		.dropDestination(for: URL.self) { u, _ in if let f = u.first, m.step == .missing || m.step == .needsBase { m.took(f); return true }; return false }
		.environment(\.colorScheme, .dark)
	}
}

final class Delegate: NSObject, NSApplicationDelegate {
	var window: NSWindow!
	func applicationDidFinishLaunching(_ n: Notification) {
		let menu = NSMenu(), item = NSMenuItem(), sub = NSMenu(); menu.addItem(item); item.submenu = sub
		sub.addItem(withTitle: "Uninstall…", action: #selector(uninstall), keyEquivalent: "").target = self
		sub.addItem(.separator()); sub.addItem(withTitle: "Quit GeneralsX Modern", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q"); NSApp.mainMenu = menu
		window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 720, height: 420), styleMask: [.titled, .closable, .miniaturizable, .fullSizeContentView], backing: .buffered, defer: false)
		window.title = "GeneralsX Modern"; window.titleVisibility = .hidden; window.titlebarAppearsTransparent = true; window.isReleasedWhenClosed = false
		window.contentView = NSHostingView(rootView: Main(m: Model())); window.center(); window.makeKeyAndOrderFront(nil); NSApp.activate()
		if let shot = env["GXM_SHOT"] { DispatchQueue.main.asyncAfter(deadline: .now() + 2) {
			let v = self.window.contentView!, r = v.bitmapImageRepForCachingDisplay(in: v.bounds)!
			v.cacheDisplay(in: v.bounds, to: r); try? r.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: shot)); NSApp.terminate(nil)
		} }
	}
	func applicationShouldTerminateAfterLastWindowClosed(_ a: NSApplication) -> Bool { NSApp.activationPolicy() == .regular }
	@objc func uninstall() {
		let a = NSAlert(); a.messageText = "Remove the game copy?"; a.informativeText = "This moves the copy that GeneralsX Modern made to the Trash. Your original game, saves and options stay. Then drag the app to the Trash."
		a.addButton(withTitle: "Move to Trash"); a.addButton(withTitle: "Cancel")
		if a.runModal() == .alertFirstButtonReturn { try? fm.trashItem(at: support, resultingItemURL: nil); NSApp.terminate(nil) }
	}
}

@main struct Boot {
	@MainActor static func main() { let d = Delegate(); NSApplication.shared.delegate = d; NSApp.setActivationPolicy(.regular); withExtendedLifetime(d) { NSApp.run() } }
}
