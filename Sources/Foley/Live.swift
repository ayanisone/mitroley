import AppKit
import CryptoKit
import Foundation
import Network

// mitroley. Copyright © 2026 Ayan Mitra. All rights reserved.

// Several people working on one session at the same time, over the same network.
//
// One person shares the session and the others join it with a code. Every copy keeps the whole session, and what
// travels is only what changed: after each edit a copy compares the session with what everyone last agreed on and
// sends the difference, a clip's start, a fader, a new track. The one sharing passes each change on to the others.
// Two people changing the same thing at once: the later one stands. Now and then the copies compare a fingerprint of
// the session, and one that has drifted asks for the whole thing again.
//
// Nothing about how the timeline or the mixer make their edits is different. They change the session as they always
// have; this watches the one place every change passes through.

// MARK: What changed

/// The session as plain values (as it is saved), and the differences between two of them.
enum LivePatch {
    typealias Op = [String: Any]

    /// Each person keeps their own: the loop they are playing, and links to other cuts on their own disk.
    static let own: Set<String> = ["loopStart", "loopEnd", "previousVersion", "nextVersion"]

    static func tree(_ p: Project) -> [String: Any] {
        guard let data = try? JSONEncoder().encode(p), var t = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return [:] }
        for k in own { t[k] = nil }
        return t
    }

    static func project(_ tree: Any) -> Project? {
        guard let data = try? JSONSerialization.data(withJSONObject: tree) else { return nil }
        return try? JSONDecoder().decode(Project.self, from: data)
    }

    static func fingerprint(_ tree: Any) -> String {
        guard let data = try? JSONSerialization.data(withJSONObject: tree, options: [.sortedKeys]) else { return "" }
        return SHA256.hash(data: data).prefix(12).map { String(format: "%02x", $0) }.joined()
    }

    /// The ids of a list whose every entry has one (tracks, clips, scenes): such a list is compared entry by entry.
    private static func ids(_ list: [Any]) -> [String]? {
        var out: [String] = []
        var seen = Set<String>()
        for e in list {
            guard let id = (e as? [String: Any])?["id"] as? String, seen.insert(id).inserted else { return nil }
            out.append(id)
        }
        return out
    }

    private static func same(_ a: Any?, _ b: Any?) -> Bool {
        if a == nil && b == nil { return true }
        guard let a = a as? NSObject, let b = b as? NSObject else { return false }
        return a.isEqual(b)
    }

    /// What has to be done to `a` to make it `b`: values set, values removed, lists put in a new order.
    static func diff(_ a: Any?, _ b: Any?, _ path: [String] = [], into out: inout [Op]) {
        if let x = a as? [String: Any], let y = b as? [String: Any] {
            for k in Set(x.keys).union(y.keys).sorted() {
                if y[k] == nil { out.append(["p": path + [k], "d": true]) } else { diff(x[k], y[k], path + [k], into: &out) }
            }
            return
        }
        if let x = a as? [Any], let y = b as? [Any], let xi = ids(x), let yi = ids(y) {
            var old: [String: Any] = [:]
            for (i, id) in xi.enumerated() { old[id] = x[i] }
            let now = Set(yi)
            for id in xi where !now.contains(id) { out.append(["p": path + ["#" + id], "d": true]) }
            for (i, id) in yi.enumerated() {
                if let was = old[id] { diff(was, y[i], path + ["#" + id], into: &out) } else { out.append(["p": path + ["#" + id], "v": y[i]]) }
            }
            // New entries are added at the end, so an order is only sent when that is not where they belong.
            if xi.filter({ now.contains($0) }) + yi.filter({ old[$0] == nil }) != yi { out.append(["p": path, "o": yi]) }
            return
        }
        if !same(a, b), let b { out.append(["p": path, "v": b]) }
    }

    private enum Change { case same, to(Any), gone }

    /// One difference put into a session. A difference that no longer has a place (its clip was deleted meanwhile) does nothing.
    static func apply(_ root: Any, _ op: Op) -> Any {
        guard let p = op["p"] as? [String] else { return root }
        if case .to(let v) = put(root, p[...], op) { return v }
        return root
    }

    private static func put(_ node: Any?, _ path: ArraySlice<String>, _ op: Op) -> Change {
        guard let k = path.first else {
            if op["d"] != nil { return .gone }
            if let order = op["o"] as? [String] {
                guard let list = node as? [Any] else { return .same }
                var by: [String: Any] = [:]
                var rest: [Any] = []
                for e in list {
                    if let id = (e as? [String: Any])?["id"] as? String, order.contains(id) { by[id] = e } else { rest.append(e) }
                }
                return .to(order.compactMap { by[$0] } + rest)
            }
            if let v = op["v"] { return .to(v) }
            return .same
        }
        let rest = path.dropFirst()
        if k.hasPrefix("#") {
            guard var list = node as? [Any] else { return .same }
            let id = String(k.dropFirst())
            let i = list.firstIndex { (($0 as? [String: Any])?["id"] as? String) == id }
            switch put(i.map { list[$0] }, rest, op) {
            case .same: return .same
            case .gone:
                guard let i else { return .same }
                list.remove(at: i)
            case .to(let v):
                if let i { list[i] = v } else if rest.isEmpty { list.append(v) } else { return .same }
            }
            return .to(list)
        }
        guard var d = node as? [String: Any] else { return .same }
        switch put(d[k], rest, op) {
        case .same: return .same
        case .gone: d[k] = nil
        case .to(let v):
            guard d[k] != nil || rest.isEmpty else { return .same }
            d[k] = v
        }
        return .to(d)
    }

    /// Every file the session plays: its sounds, its film, the rooms it has recorded.
    static func files(_ p: Project) -> Set<String> {
        var out = Set<String>()
        for t in p.tracks { for c in t.clips { for k in c.takes where !k.file.isEmpty { out.insert(k.file) } } }
        if let v = p.video?.path, !v.isEmpty { out.insert(v) }
        for s in p.spaces { if let ir = s.ir, !ir.isEmpty { out.insert(ir) } }
        return out
    }
}

// MARK: The line between two copies

/// One other copy in the session. Messages are sent ahead of files, so a long file never holds up an edit.
@MainActor
final class LiveLink {
    struct Incoming { let file: String; let temp: URL; let handle: FileHandle; let size: Int; var got = 0 }

    let wire: LiveWire
    var id = ""
    var name = ""
    var tint = 0
    var greeted = false
    var incoming: [UInt32: Incoming] = [:]
    var onReady: (() -> Void)?
    var onMessage: (([String: Any]) -> Void)?
    var onChunk: ((UInt32, Data) -> Void)?
    var onClose: ((LiveEnd?) -> Void)?

    private var urgent: [(UInt8, Data)] = []
    private var files: [(FileHandle, UInt32)] = []
    private var busy = false
    private var closed = false

    init(_ wire: LiveWire) { self.wire = wire }

    func start() {
        wire.onOpen = { [weak self] in self?.onReady?() }
        wire.onFrame = { [weak self] kind, payload in self?.got(kind, payload) }
        wire.onEnd = { [weak self] why in self?.finish(why) }
        wire.open()
    }

    func close() {
        guard !closed else { return }
        closed = true
        onClose = nil
        for i in incoming.values { try? i.handle.close(); try? FileManager.default.removeItem(at: i.temp) }
        for f in files { try? f.0.close() }
        wire.shut()
    }

    private func finish(_ why: LiveEnd?) {
        guard !closed else { return }
        let tell = onClose
        close()
        tell?(why)
    }

    func send(_ message: [String: Any]) {
        guard !closed, let d = try? JSONSerialization.data(withJSONObject: message) else { return }
        urgent.append((0, d))
        pump()
    }

    /// Sends a file in pieces, then says it is complete.
    func sendFile(_ url: URL, as n: UInt32) {
        guard !closed, let h = try? FileHandle(forReadingFrom: url) else { send(["t": "done", "n": Int(n), "failed": true]); return }
        files.append((h, n))
        pump()
    }

    private func pump() {
        guard !busy, !closed else { return }
        let out: (UInt8, Data)
        if !urgent.isEmpty {
            out = urgent.removeFirst()
        } else if let (h, n) = files.first {
            if let piece = try? h.read(upToCount: 256 * 1024), !piece.isEmpty {
                var p = Data()
                var be = n.bigEndian
                withUnsafeBytes(of: &be) { p.append(contentsOf: $0) }
                p.append(piece)
                out = (1, p)
            } else {
                try? h.close()
                files.removeFirst()
                out = (0, (try? JSONSerialization.data(withJSONObject: ["t": "done", "n": Int(n)])) ?? Data())
            }
        } else { return }
        busy = true
        wire.send(out.0, out.1) { [weak self] in
            self?.busy = false
            self?.pump()
        }
    }

    private func got(_ kind: UInt8, _ payload: Data) {
        guard !closed else { return }
        if kind == 0 {
            if let m = try? JSONSerialization.jsonObject(with: payload) as? [String: Any] { onMessage?(m) }
        } else if kind == 1, payload.count >= 4 {
            let p = payload.startIndex
            let n = UInt32(payload[p]) << 24 | UInt32(payload[p + 1]) << 16 | UInt32(payload[p + 2]) << 8 | UInt32(payload[p + 3])
            onChunk?(n, Data(payload[(p + 4)...]))
        }
    }
}

// MARK: The shared session

@MainActor @Observable
final class LiveSession {
    enum Role { case off, host, guest }
    struct Person: Identifiable, Equatable {
        let id: String
        var name: String
        var tint: Int
        /// Where on the timeline their pointer is, in seconds.
        var time: Double?
    }
    struct Found: Identifiable, Hashable {
        var id: String { name }
        let name: String
        let endpoint: NWEndpoint
    }

    static let service = "_mitroley._tcp"
    static let version = 1

    private(set) var role = Role.off
    /// The code the others type to join. Shown by the one sharing.
    private(set) var code = ""
    /// Everyone else in the session.
    private(set) var people: [Person] = []
    /// Joining, and not in yet.
    private(set) var connecting = false
    /// The sound or film being brought over just now, by name.
    private(set) var fetching: String?
    /// Sessions being shared on this network, for the list to join from.
    private(set) var found: [Found] = []
    private(set) var port: UInt16 = 0
    var problem: String?
    /// The code that lets people on other networks join, through the relay. Empty when there is no relay.
    private(set) var invite = ""
    private(set) var relayProblem: String?
    /// The relay server's address: what lets people on different networks work together.
    var relay: String {
        get { UserDefaults.standard.string(forKey: "liveRelay") ?? "" }
        set { UserDefaults.standard.set(newValue.trimmingCharacters(in: .whitespacesAndNewlines), forKey: "liveRelay") }
    }

    var on: Bool { role != .off }
    var myName: String {
        get { UserDefaults.standard.string(forKey: "liveName").flatMap { $0.isEmpty ? nil : $0 } ?? (NSFullUserName().split(separator: " ").first.map(String.init) ?? "Me") }
        set { UserDefaults.standard.set(newValue.trimmingCharacters(in: .whitespacesAndNewlines), forKey: "liveName") }
    }
    /// Where the pointer is on the timeline right now, in seconds. Set by the timeline.
    @ObservationIgnored var locate: (() -> Double?)?

    @ObservationIgnored private unowned let store: Store
    @ObservationIgnored private var listener: NWListener?
    @ObservationIgnored private var browser: NWBrowser?
    @ObservationIgnored private var hub: RelayHub?
    @ObservationIgnored private var links: [LiveLink] = []       // sharing: everyone who joined. Joined: the one sharing.
    @ObservationIgnored private var waiting: [LiveLink] = []     // connected, not yet said who they are
    @ObservationIgnored private var me = "host"
    @ObservationIgnored private var myTint = 0
    @ObservationIgnored private var nextTint = 1
    /// What every copy last agreed the session is.
    @ObservationIgnored private var base: [String: Any] = [:]
    @ObservationIgnored private var inSession = false
    @ObservationIgnored private var home: URL?
    @ObservationIgnored private var joining = false
    @ObservationIgnored private var work: DispatchWorkItem?
    @ObservationIgnored private var timer: Timer?
    @ObservationIgnored private var ticks = 0
    @ObservationIgnored private var lastActive = 0.0
    @ObservationIgnored private var lastPointer: Double?
    /// Someone has just joined and does not know where this pointer is yet.
    @ObservationIgnored private var pointerOwed = false
    @ObservationIgnored private var strangers = 0
    /// Other people's changes, in the order they came, so a step back can be brought up to date with them.
    @ObservationIgnored private var log: [[LivePatch.Op]] = []
    @ObservationIgnored private var logStart = 0
    // Files
    @ObservationIgnored private var asking: (file: String, until: Double)?
    @ObservationIgnored private var later: [String: Double] = [:]
    @ObservationIgnored private var owner: [String: String] = [:]
    @ObservationIgnored private var tried: [String: Set<String>] = [:]
    @ObservationIgnored private var nextTransfer: UInt32 = 1

    init(store: Store) { self.store = store }

    // MARK: Undo

    var mark: Int { logStart + log.count }

    /// A step kept for undo, with everything the others have done since it was kept put in.
    func caughtUp(_ p: Project, from mark: Int) -> Project {
        let start = mark - logStart
        guard start >= 0, start < log.count else { return p }
        var t: Any = LivePatch.tree(p)
        for ops in log[start...] { for op in ops { t = LivePatch.apply(t, op) } }
        guard var out = LivePatch.project(t) else { return p }
        out.loopStart = p.loopStart; out.loopEnd = p.loopEnd
        out.previousVersion = p.previousVersion; out.nextVersion = p.nextVersion
        return out
    }

    // MARK: Starting and stopping

    private static func newCode() -> String {
        let letters = Array("ABCDEFGHJKMNPQRSTUVWXYZ23456789")
        return String((0..<6).map { _ in letters[Int.random(in: 0..<letters.count)] })
    }

    /// A line only someone with the code can open: the code is the key both ends hold.
    private static func parameters(_ code: String) -> NWParameters {
        let tls = NWProtocolTLS.Options()
        let key = Data(SHA256.hash(data: Data(("mitroley live " + code.uppercased()).utf8)))
        let keyData = key.withUnsafeBytes { DispatchData(bytes: $0) }
        let who = Data("mitroley".utf8).withUnsafeBytes { DispatchData(bytes: $0) }
        sec_protocol_options_add_pre_shared_key(tls.securityProtocolOptions, keyData as __DispatchData, who as __DispatchData)
        sec_protocol_options_append_tls_ciphersuite(tls.securityProtocolOptions, tls_ciphersuite_t(rawValue: UInt16(TLS_PSK_WITH_AES_128_GCM_SHA256))!)
        sec_protocol_options_set_min_tls_protocol_version(tls.securityProtocolOptions, .TLSv12)
        sec_protocol_options_set_max_tls_protocol_version(tls.securityProtocolOptions, .TLSv12)
        let tcp = NWProtocolTCP.Options()
        tcp.enableKeepalive = true
        tcp.keepaliveIdle = 10
        tcp.noDelay = true
        return NWParameters(tls: tls, tcp: tcp)
    }

    /// Shares the open session with people on the same network.
    func share() {
        guard role == .off else { return }
        problem = nil
        code = Self.newCode()
        guard let l = try? NWListener(using: Self.parameters(code)) else { problem = "Sharing could not start on this network."; return }
        l.service = NWListener.Service(name: "\(myName): \(store.project.name)", type: Self.service)
        l.newConnectionHandler = { [weak self] conn in MainActor.assumeIsolated { self?.accept(conn) } }
        l.stateUpdateHandler = { [weak self] state in
            MainActor.assumeIsolated {
                guard let self, self.listener === l else { return }
                switch state {
                case .ready: self.port = l.port?.rawValue ?? 0
                case .failed: self.problem = "Sharing stopped: the network went away."; self.stop()
                default: break
                }
            }
        }
        l.start(queue: .main)
        listener = l
        role = .host
        me = "host"; myTint = 0; nextTint = 1
        home = store.folder
        base = LivePatch.tree(store.project)
        inSession = true
        strangers = 0
        begin()
        reach(tries: 0)
    }

    /// Opens the session to people on other networks, when a relay server is set.
    private func reach(tries: Int) {
        hub?.shut(); hub = nil
        invite = ""
        relayProblem = nil
        guard role == .host, !relay.trimmingCharacters(in: .whitespaces).isEmpty else { return }
        let letters = Array("ABCDEFGHJKMNPQRSTUVWXYZ23456789")
        func some(_ n: Int) -> String { String((0..<n).map { _ in letters[Int.random(in: 0..<letters.count)] }) }
        let room = some(4), secret = some(8)
        guard let url = RelaySocket.address(relay, path: "/host/" + room) else { relayProblem = "That relay address cannot be used. It should look like relay.example.com or wss://relay.example.com."; return }
        let h = RelayHub(url, key: LiveSeal.key(secret: secret, room: room))
        h.onReady = { [weak self, weak h] in
            guard let self, self.hub === h else { return }
            self.invite = room + "-" + secret.prefix(4) + "-" + secret.suffix(4)
        }
        h.onGuest = { [weak self] wire in self?.admit(wire) }
        h.onEnd = { [weak self, weak h] why in
            guard let self, self.hub === h else { return }
            self.hub = nil
            self.invite = ""
            // The name picked for the session at the relay is in use: pick another.
            if why == .taken, tries < 4 { self.reach(tries: tries + 1); return }
            self.relayProblem = why == .full ? "The relay server is busy. People on this network can still join." : "The relay server could not be reached, so only people on this network can join."
        }
        hub = h
        h.open()
    }

    /// The whole invite to send someone: where the relay is and the session's code, in one line to paste.
    var fullInvite: String { invite.isEmpty ? "" : relay.trimmingCharacters(in: .whitespaces) + "#" + invite }

    /// Joins a session someone on the network is sharing.
    func join(_ endpoint: NWEndpoint, code: String) {
        guard role == .off else { return }
        problem = nil
        let typed = code.trimmingCharacters(in: .whitespacesAndNewlines).uppercased()
        guard typed.count == 6 else { problem = "The code is six letters and numbers."; return }
        enter(StreamWire(NWConnection(to: endpoint, using: Self.parameters(typed))), far: false)
    }

    /// The parts of an invite: the relay it goes through (when the invite names one), the session's name at the relay, and the secret.
    static func parts(of invite: String) -> (relay: String?, room: String, secret: String)? {
        var text = invite.trimmingCharacters(in: .whitespacesAndNewlines)
        var relay: String?
        if let hash = text.lastIndex(of: "#") {
            relay = String(text[..<hash])
            text = String(text[text.index(after: hash)...])
        }
        let code = text.uppercased().filter { $0.isLetter || $0.isNumber }
        guard code.count == 12 else { return nil }
        return (relay.flatMap { $0.isEmpty ? nil : $0 }, String(code.prefix(4)), String(code.suffix(8)))
    }

    /// Whether what was typed is an invite to a session on another network (and not a six-character code for this one).
    static func isInvite(_ text: String) -> Bool { parts(of: text) != nil }

    /// Joins a session on another network, through the relay, with the invite its owner sent.
    func join(invite: String) {
        guard role == .off else { return }
        problem = nil
        guard let p = Self.parts(of: invite) else { problem = "An invite is twelve letters and numbers, like ABCD-EFGH-JKMN."; return }
        guard let url = RelaySocket.address(p.relay ?? relay, path: "/join/" + p.room) else {
            problem = "This invite does not say which relay server it goes through. Ask for the full invite, or put the relay's address in below."
            return
        }
        enter(GuestRelayWire(url, key: LiveSeal.key(secret: p.secret, room: p.room)), far: true)
    }

    private func enter(_ wire: LiveWire, far: Bool) {
        let link = LiveLink(wire)
        role = .guest
        connecting = true
        inSession = false
        links = [link]
        link.onReady = { [weak self, weak link] in
            guard let self, let link else { return }
            link.send(["t": "hello", "name": self.myName, "v": Self.version])
        }
        link.onMessage = { [weak self, weak link] m in if let self, let link { self.got(m, from: link) } }
        link.onChunk = { [weak self, weak link] n, d in if let self, let link { self.piece(n, d, from: link) } }
        link.onClose = { [weak self] why in
            guard let self else { return }
            let was = self.inSession
            self.end()
            if was { self.store.say("The shared session ended. Your copy of it is kept.") } else if self.problem == nil { self.problem = Self.why(why, far: far) }
        }
        link.start()
        // A wrong code or a Mac that cannot be reached does not always say so.
        DispatchQueue.main.asyncAfter(deadline: .now() + 14) { [weak self, weak link] in
            guard let self, let link, self.links.first === link, self.connecting else { return }
            self.end()
            self.problem = Self.why(far ? .noRelay : .unreachable, far: far)
        }
        begin()
    }

    static let unreachable = "This Mac found the session but could not reach the Mac sharing it. Either that Mac's firewall is not letting mitroley accept connections (System Settings, Network, Firewall), or this Wi-Fi keeps devices apart, as many office and guest networks do. Try a phone hotspot or another network."

    /// Why joining failed, in words: a wrong code and a Mac that cannot be reached are different problems.
    private static func why(_ end: LiveEnd?, far: Bool) -> String {
        switch end {
        case .wrongCode: return far ? "That invite was not accepted. Check it with the person sharing." : "That code was not accepted. Check it with the person sharing: it is six letters and numbers."
        case .gone, .hostEnded: return "That session is not being shared any more. Ask the person sharing to start again and send the new " + (far ? "invite." : "code.")
        case .unreachable: return unreachable
        case .noRelay: return "The relay server could not be reached. Check its address and that this Mac is online."
        case .full: return "That session is full, or the relay server is busy. Try again in a moment."
        default: return far ? "Could not join. Check the invite and that this Mac is online." : "Could not join. Check the code, and that both Macs are on the same network."
        }
    }

    /// Stops sharing, or leaves the session joined.
    func stop() {
        guard role != .off else { return }
        flush()
        for l in links { l.send(["t": role == .host ? "end" : "bye"]) }
        let all = links + waiting
        // A moment for the goodbye to leave.
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) { for l in all { l.close() } }
        for l in all { l.onClose = nil; l.onMessage = nil }
        end()
    }

    private func end() {
        for l in links + waiting where l.onClose != nil { l.close() }
        links = []; waiting = []
        listener?.cancel(); listener = nil
        hub?.shut(); hub = nil
        invite = ""; relayProblem = nil
        timer?.invalidate(); timer = nil
        work?.cancel(); work = nil
        role = .off
        connecting = false
        inSession = false
        people = []
        code = ""; port = 0
        fetching = nil; asking = nil
        owner = [:]; tried = [:]; later = [:]
        home = nil
    }

    /// Another session was opened in the window: the shared one is left behind.
    func sessionChanged() {
        guard role != .off, !joining, let home, home.standardizedFileURL != store.folder.standardizedFileURL else { return }
        let hosting = role == .host
        stop()
        store.say(hosting ? "Sharing stopped, because another session was opened." : "You left the shared session.")
    }

    private func begin() {
        timer?.invalidate()
        ticks = 0
        let t = Timer(timeInterval: 0.12, repeats: true) { [weak self] _ in MainActor.assumeIsolated { self?.tick() } }
        RunLoop.main.add(t, forMode: .common)
        timer = t
    }

    // MARK: Finding sessions to join

    func look() {
        guard browser == nil else { return }
        let b = NWBrowser(for: .bonjour(type: Self.service, domain: nil), using: NWParameters())
        b.browseResultsChangedHandler = { [weak self] results, _ in
            MainActor.assumeIsolated {
                self?.found = results.compactMap { r in
                    if case .service(let name, _, _, _) = r.endpoint { return Found(name: name, endpoint: r.endpoint) }
                    return nil
                }.sorted { $0.name < $1.name }
            }
        }
        b.start(queue: .main)
        browser = b
    }

    func stopLooking() {
        browser?.cancel()
        browser = nil
        found = []
    }

    // MARK: Changes

    /// The session was changed here. Sent a moment later, so a drag goes out as a few changes and not hundreds.
    func localChanged() {
        guard inSession, work == nil else { return }
        let w = DispatchWorkItem { [weak self] in self?.work = nil; self?.flush() }
        work = w
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.05, execute: w)
    }

    private func flush() {
        work?.cancel(); work = nil
        guard inSession else { return }
        let now = LivePatch.tree(store.project)
        var ops: [LivePatch.Op] = []
        LivePatch.diff(base, now, into: &ops)
        guard !ops.isEmpty else { return }
        base = now
        lastActive = CFAbsoluteTimeGetCurrent()
        for l in links where l.greeted || role == .guest { l.send(["t": "ops", "ops": ops]) }
    }

    /// Someone else's changes, put into the session here.
    private func take(_ ops: [LivePatch.Op], from link: LiveLink) {
        guard inSession else { return }
        flush()
        var next: Any = base
        for op in ops { next = LivePatch.apply(next, op) }
        guard let tree = next as? [String: Any], let p = LivePatch.project(tree) else {
            // Something this copy cannot read. Agree again from the whole session.
            if role == .guest { link.send(["t": "resync"]) } else { link.send(["t": "full", "tree": base]) }
            return
        }
        log.append(ops)
        if log.count > 6000 { log.removeFirst(2000); logStart += 2000 }
        store.takeRemote(p)
        base = LivePatch.tree(store.project)
        lastActive = CFAbsoluteTimeGetCurrent()
        if role == .host {
            for l in links where l !== link && l.greeted { l.send(["t": "ops", "ops": ops]) }
            for f in missing() where owner[f] == nil { owner[f] = link.id }
        }
        chase()
    }

    private func replace(with tree: [String: Any]) {
        guard let p = LivePatch.project(tree) else { return }
        // Everything is new: a step back from before this could undo what the others did.
        var all: [LivePatch.Op] = []
        LivePatch.diff(base, tree, into: &all)
        if !all.isEmpty { log.append(all) }
        store.takeRemote(p)
        base = LivePatch.tree(store.project)
        lastActive = CFAbsoluteTimeGetCurrent()
        chase()
    }

    // MARK: People

    private func accept(_ conn: NWConnection) { admit(StreamWire(conn)) }

    /// Someone has connected, on this network or through the relay. They are let in once they say who they are.
    private func admit(_ wire: LiveWire) {
        guard role == .host, links.count + waiting.count < 12 else { wire.shut(); return }
        let link = LiveLink(wire)
        waiting.append(link)
        link.onMessage = { [weak self, weak link] m in if let self, let link { self.got(m, from: link) } }
        link.onChunk = { [weak self, weak link] n, d in if let self, let link { self.piece(n, d, from: link) } }
        link.onClose = { [weak self, weak link] _ in if let self, let link { self.left(link) } }
        link.start()
        // Someone who connects and never says who they are is not kept.
        DispatchQueue.main.asyncAfter(deadline: .now() + 10) { [weak self, weak link] in
            guard let self, let link, !link.greeted else { return }
            self.left(link)
            link.close()
        }
    }

    private func left(_ link: LiveLink) {
        if !link.greeted {
            waiting.removeAll { $0 === link }
            // Many tries that never get in: someone guessing the code.
            strangers += 1
            if strangers > 40, role == .host { stop(); store.say("Sharing was stopped: too many tries to join with a wrong code.", error: true) }
            return
        }
        links.removeAll { $0 === link }
        people.removeAll { $0.id == link.id }
        for f in owner.keys where owner[f] == link.id { owner[f] = nil }
        if let a = asking, link.incoming.values.contains(where: { $0.file == a.file }) { asking = nil; fetching = nil }
        store.say("\(link.name) left the session.")
        roster()
    }

    private func roster() {
        guard role == .host else { return }
        let all: [[String: Any]] = [["id": "host", "name": myName, "tint": 0]] + links.filter(\.greeted).map { l in
            ["id": l.id, "name": l.name, "tint": l.tint, "time": people.first { $0.id == l.id }?.time ?? NSNull()]
        }
        pointerOwed = true
        for l in links where l.greeted { l.send(["t": "people", "list": all]) }
    }

    private func read(people list: [[String: Any]]) {
        let old = people
        people = list.compactMap { e in
            guard let id = e["id"] as? String, id != me, let name = e["name"] as? String else { return nil }
            return Person(id: id, name: name, tint: e["tint"] as? Int ?? 0, time: old.first { $0.id == id }?.time ?? e["time"] as? Double)
        }
    }

    private func tick() {
        ticks += 1
        guard inSession else { return }
        // Where the pointer is, when it has moved.
        var at = locate?()
        if let v = at { at = (v * 100).rounded() / 100 }
        if at != lastPointer || pointerOwed {
            lastPointer = at
            pointerOwed = false
            let m: [String: Any] = ["t": "ptr", "id": me, "time": at ?? NSNull()]
            for l in links where l.greeted || role == .guest { l.send(m) }
        }
        if ticks % 16 == 0 {
            if let a = asking, CFAbsoluteTimeGetCurrent() > a.until { asking = nil; fetching = nil; later[a.file] = CFAbsoluteTimeGetCurrent() + 5 }
            chase()
        }
        // Now and then, when nobody is editing, the copies check that they still hold the same session.
        if ticks % 25 == 0, role == .host, !links.isEmpty, work == nil, CFAbsoluteTimeGetCurrent() - lastActive > 1 {
            let h = LivePatch.fingerprint(base)
            for l in links where l.greeted { l.send(["t": "hash", "h": h]) }
        }
    }

    // MARK: Messages

    private func got(_ m: [String: Any], from link: LiveLink) {
        let t = m["t"] as? String ?? ""
        if role == .host, !link.greeted {
            guard t == "hello" else { return }
            guard m["v"] as? Int == Self.version else {
                link.send(["t": "no", "why": "This Mac has a different version of mitroley. Update both to the same one."])
                return
            }
            flush()
            link.greeted = true
            link.id = UUID().uuidString
            link.name = String((m["name"] as? String ?? "Guest").prefix(40))
            link.tint = nextTint
            nextTint += 1
            waiting.removeAll { $0 === link }
            links.append(link)
            people.append(Person(id: link.id, name: link.name, tint: link.tint))
            link.send(["t": "welcome", "id": link.id, "tint": link.tint, "session": store.project.name, "tree": base])
            roster()
            store.say("\(link.name) joined the session.")
            return
        }
        switch t {
        case "welcome":
            guard role == .guest, connecting, let tree = m["tree"] as? [String: Any], let p = LivePatch.project(tree) else { return }
            me = m["id"] as? String ?? "guest"
            myTint = m["tint"] as? Int ?? 1
            link.greeted = true
            // The session gets a folder of its own here, so nothing already on this Mac is touched.
            joining = true
            store.create(named: (m["session"] as? String ?? "Session") + " shared")
            joining = false
            home = store.folder
            store.takeRemote(p)
            base = LivePatch.tree(store.project)
            connecting = false
            inSession = true
            chase()
        case "no":
            problem = m["why"] as? String ?? "Could not join."
            end()
        case "ops":
            if let ops = m["ops"] as? [LivePatch.Op] { take(ops, from: link) }
        case "people":
            if let list = m["list"] as? [[String: Any]] { read(people: list) }
        case "ptr":
            let id = role == .host ? link.id : (m["id"] as? String ?? "")
            if let i = people.firstIndex(where: { $0.id == id }) { people[i].time = m["time"] as? Double }
            if role == .host { for l in links where l !== link && l.greeted { l.send(["t": "ptr", "id": id, "time": m["time"] ?? NSNull()]) } }
        case "hash":
            guard role == .guest, inSession, work == nil, CFAbsoluteTimeGetCurrent() - lastActive > 1 else { return }
            var ops: [LivePatch.Op] = []
            LivePatch.diff(base, LivePatch.tree(store.project), into: &ops)
            if ops.isEmpty, LivePatch.fingerprint(base) != m["h"] as? String { link.send(["t": "resync"]) }
        case "resync":
            guard role == .host else { return }
            flush()
            link.send(["t": "full", "tree": base])
        case "full":
            if role == .guest, let tree = m["tree"] as? [String: Any] { replace(with: tree) }
        case "want":
            if let f = m["file"] as? String { serve(f, to: link) }
        case "nofile":
            guard let f = m["file"] as? String, asking?.file == f else { return }
            asking = nil; fetching = nil
            if role == .host { tried[f, default: []].insert(link.id) } else { later[f] = CFAbsoluteTimeGetCurrent() + 4 }
            chase()
        case "file":
            if let f = m["file"] as? String, let n = m["n"] as? Int { begin(f, UInt32(n), size: m["size"] as? Int ?? 0, from: link) }
        case "done":
            if let n = m["n"] as? Int { finish(UInt32(n), failed: m["failed"] as? Bool == true, from: link) }
        case "end":
            guard role == .guest else { return }
            let who = people.first { $0.id == "host" }?.name ?? "The host"
            link.onClose = nil
            end()
            store.say("\(who) stopped sharing. Your copy of the session is kept.")
        case "bye":
            if role == .host { left(link); link.close() }
        default: break
        }
    }

    // MARK: Sounds and the film

    /// The files the session plays that are not on this Mac yet.
    private func missing() -> [String] {
        LivePatch.files(store.project).filter { !FileManager.default.fileExists(atPath: Store.locate($0, in: store.folder).path) }.sorted()
    }

    /// Asks for the next file that is not here, one at a time.
    private func chase() {
        guard inSession, asking == nil else { return }
        let now = CFAbsoluteTimeGetCurrent()
        for f in missing() where (later[f] ?? 0) < now {
            let target: LiveLink?
            if role == .guest { target = links.first } else {
                let open = links.filter { $0.greeted && !(tried[f]?.contains($0.id) ?? false) }
                target = open.first { $0.id == owner[f] } ?? open.first
                if target == nil { tried[f] = nil; later[f] = now + 6 }
            }
            guard let target else { continue }
            asking = (f, now + 15)
            target.send(["t": "want", "file": f])
            return
        }
    }

    /// Sends a file to someone who asked. Only files the session itself plays are ever sent.
    private func serve(_ file: String, to link: LiveLink) {
        let url = Store.locate(file, in: store.folder)
        guard inSession, link.greeted, LivePatch.files(store.project).contains(file), FileManager.default.fileExists(atPath: url.path) else {
            link.send(["t": "nofile", "file": file])
            return
        }
        let n = nextTransfer
        nextTransfer &+= 1
        let size = ((try? FileManager.default.attributesOfItem(atPath: url.path))?[.size] as? Int) ?? 0
        link.send(["t": "file", "file": file, "n": Int(n), "size": size])
        link.sendFile(url, as: n)
    }

    /// Where a file that was sent over is kept. Never outside the session's own folder.
    private func place(for file: String) -> URL? {
        if file.hasPrefix("/") { return Store.sharedCopy(of: file, in: store.folder) }
        let parts = file.split(separator: "/", omittingEmptySubsequences: false)
        guard !parts.isEmpty, !parts.contains(where: { $0.isEmpty || $0 == ".." || $0 == "." || $0.hasPrefix("~") }) else { return nil }
        return store.folder.appendingPathComponent(file)
    }

    private func begin(_ file: String, _ n: UInt32, size: Int, from link: LiveLink) {
        guard inSession, asking?.file == file, place(for: file) != nil else { return }
        let dir = store.folder.appendingPathComponent(".incoming", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let temp = dir.appendingPathComponent(UUID().uuidString)
        FileManager.default.createFile(atPath: temp.path, contents: nil)
        guard let h = try? FileHandle(forWritingTo: temp) else { return }
        link.incoming[n] = .init(file: file, temp: temp, handle: h, size: size)
        asking = (file, CFAbsoluteTimeGetCurrent() + 15)
        fetching = (file as NSString).lastPathComponent
    }

    private func piece(_ n: UInt32, _ data: Data, from link: LiveLink) {
        guard var i = link.incoming[n] else { return }
        try? i.handle.write(contentsOf: data)
        i.got += data.count
        link.incoming[n] = i
        if asking?.file == i.file { asking = (i.file, CFAbsoluteTimeGetCurrent() + 15) }
    }

    private func finish(_ n: UInt32, failed: Bool, from link: LiveLink) {
        guard let i = link.incoming.removeValue(forKey: n) else { return }
        try? i.handle.close()
        if asking?.file == i.file { asking = nil }
        fetching = nil
        guard !failed, i.got == i.size || i.size == 0, inSession, let dest = place(for: i.file) else {
            try? FileManager.default.removeItem(at: i.temp)
            later[i.file] = CFAbsoluteTimeGetCurrent() + 5
            return
        }
        try? FileManager.default.createDirectory(at: dest.deletingLastPathComponent(), withIntermediateDirectories: true)
        try? FileManager.default.removeItem(at: dest)
        do { try FileManager.default.moveItem(at: i.temp, to: dest) } catch { later[i.file] = CFAbsoluteTimeGetCurrent() + 5; return }
        store.mediaArrived(video: store.project.video?.path == i.file)
        chase()
    }

    // MARK: For checking

    /// The state of the session, for tests.
    func report() -> [String: Any] {
        let t0 = CFAbsoluteTimeGetCurrent()
        for _ in 0..<10 { var o: [LivePatch.Op] = []; LivePatch.diff(base, LivePatch.tree(store.project), into: &o) }
        let cost = (CFAbsoluteTimeGetCurrent() - t0) * 100
        return ["compare_ms": (cost * 100).rounded() / 100, "role": role == .off ? "off" : role == .host ? "host" : "guest", "in_session": inSession, "connecting": connecting, "code": code, "port": Int(port),
         "people": people.map { ["name": $0.name, "tint": $0.tint, "time": $0.time ?? -1] as [String: Any] },
         "fingerprint": LivePatch.fingerprint(LivePatch.tree(store.project)), "agreed": LivePatch.fingerprint(base),
         "missing": missing(), "fetching": fetching ?? "", "problem": problem ?? "", "invite": fullInvite, "relay_problem": relayProblem ?? "", "found": found.map(\.name),
         "tracks": store.project.tracks.count, "clips": store.project.tracks.reduce(0) { $0 + $1.clips.count }, "folder": store.folder.path]
    }
}
