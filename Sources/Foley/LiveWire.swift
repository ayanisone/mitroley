import CommonCrypto
import CryptoKit
import Foundation
import Network

// mitroley. Copyright © 2026 Ayan Mitra. All rights reserved.

// How two copies in a shared session reach each other. On the same network they connect straight to one another. From
// different networks they each connect out to a relay, a small program on a server, which passes messages between
// them. The relay is not trusted with anything: every message is locked on the Mac with a key made from the secret
// half of the invite, which the relay is never sent.

/// Why a connection ended.
enum LiveEnd { case wrongCode, unreachable, gone, hostEnded, noRelay, taken, full }

/// A line to one other copy. It carries whole messages, each with a kind.
@MainActor
protocol LiveWire: AnyObject {
    var onOpen: (() -> Void)? { get set }
    var onFrame: ((UInt8, Data) -> Void)? { get set }
    var onEnd: ((LiveEnd?) -> Void)? { get set }
    func open()
    func send(_ kind: UInt8, _ payload: Data, done: @escaping () -> Void)
    func shut()
}

// MARK: Straight to the other Mac

/// A connection on the same network, kept private by a key made from the code.
@MainActor
final class StreamWire: LiveWire {
    var onOpen: (() -> Void)?
    var onFrame: ((UInt8, Data) -> Void)?
    var onEnd: ((LiveEnd?) -> Void)?
    private let conn: NWConnection
    private var buffer = Data()
    private var closed = false

    init(_ conn: NWConnection) { self.conn = conn }

    func open() {
        conn.stateUpdateHandler = { [weak self] state in
            MainActor.assumeIsolated {
                guard let self else { return }
                switch state {
                case .ready: self.onOpen?(); self.read()
                case .failed(let e), .waiting(let e): self.finish(Self.reason(e))
                case .cancelled: self.finish(nil)
                default: break
                }
            }
        }
        conn.start(queue: .main)
    }

    private static func reason(_ e: NWError) -> LiveEnd? {
        switch e {
        case .tls: return .wrongCode
        case .posix(let c) where c == .ECONNREFUSED: return .gone
        case .posix(let c) where [.ETIMEDOUT, .EHOSTUNREACH, .ENETUNREACH, .EHOSTDOWN, .ENETDOWN].contains(c): return .unreachable
        case .dns: return .gone
        default: return nil
        }
    }

    func shut() {
        guard !closed else { return }
        closed = true
        conn.cancel()
    }

    private func finish(_ why: LiveEnd?) {
        guard !closed else { return }
        shut()
        onEnd?(why)
    }

    func send(_ kind: UInt8, _ payload: Data, done: @escaping () -> Void) {
        var d = Data([kind])
        var n = UInt32(payload.count).bigEndian
        withUnsafeBytes(of: &n) { d.append(contentsOf: $0) }
        d.append(payload)
        conn.send(content: d, completion: .contentProcessed { _ in MainActor.assumeIsolated { done() } })
    }

    private func read() {
        conn.receive(minimumIncompleteLength: 1, maximumLength: 1 << 20) { [weak self] data, _, done, error in
            MainActor.assumeIsolated {
                guard let self, !self.closed else { return }
                if let data, !data.isEmpty { self.buffer.append(data); self.parse() }
                if done || error != nil { self.finish(error.flatMap(Self.reason)); return }
                self.read()
            }
        }
    }

    private func parse() {
        while !closed, buffer.count >= 5 {
            let s = buffer.startIndex
            let kind = buffer[s]
            let length = Int(buffer[s + 1]) << 24 | Int(buffer[s + 2]) << 16 | Int(buffer[s + 3]) << 8 | Int(buffer[s + 4])
            guard length <= 96 << 20 else { finish(nil); return }
            guard buffer.count >= 5 + length else { return }
            let payload = Data(buffer[(s + 5)..<(s + 5 + length)])
            buffer = Data(buffer[(s + 5 + length)...])
            onFrame?(kind, payload)
        }
    }
}

// MARK: Locked messages

/// Locks and opens messages that go through the relay. The key comes from the secret half of the invite; each message
/// is numbered, so one played back later or out of order is refused.
struct LiveSeal {
    let key: SymmetricKey
    /// "H" for the one sharing, "G" for someone who joined: a message cannot be turned round and sent back.
    let mine: UInt8
    private var sent: UInt64 = 0
    private var seen: UInt64 = 0

    init(key: SymmetricKey, host: Bool) {
        self.key = key
        mine = host ? 72 : 71
    }

    /// The key for a session, from the secret half of its invite. Slow on purpose: guessing secrets one after another
    /// has to pay this cost for each guess.
    static func key(secret: String, room: String) -> SymmetricKey {
        let password = Array(secret.uppercased().utf8).map { Int8(bitPattern: $0) }
        let salt = Array(("mitroley relay " + room.uppercased()).utf8)
        var out = [UInt8](repeating: 0, count: 32)
        _ = CCKeyDerivationPBKDF(CCPBKDFAlgorithm(kCCPBKDF2), password, password.count, salt, salt.count,
                                 CCPseudoRandomAlgorithm(kCCPRFHmacAlgSHA256), 200_000, &out, out.count)
        return SymmetricKey(data: out)
    }

    mutating func lock(_ kind: UInt8, _ payload: Data) -> Data? {
        sent += 1
        var plain = Data()
        var n = sent.bigEndian
        withUnsafeBytes(of: &n) { plain.append(contentsOf: $0) }
        plain.append(kind)
        plain.append(payload)
        return try? ChaChaPoly.seal(plain, using: key, authenticating: Data([mine])).combined
    }

    mutating func unlock(_ data: Data) -> (UInt8, Data)? {
        let theirs: UInt8 = mine == 72 ? 71 : 72
        guard let box = try? ChaChaPoly.SealedBox(combined: data), let plain = try? ChaChaPoly.open(box, using: key, authenticating: Data([theirs])), plain.count >= 9 else { return nil }
        let s = plain.startIndex
        var n: UInt64 = 0
        for i in 0..<8 { n = n << 8 | UInt64(plain[s + i]) }
        guard n > seen else { return nil }
        seen = n
        return (plain[s + 8], Data(plain[(s + 9)...]))
    }
}

// MARK: Through the relay

/// One connection out to the relay.
@MainActor
final class RelaySocket {
    var onOpen: (() -> Void)?
    var onData: ((Data) -> Void)?
    var onText: (([String: Any]) -> Void)?
    var onEnd: ((LiveEnd?) -> Void)?
    private let conn: NWConnection
    private var closed = false
    private var bye: String?
    private var ping: Timer?

    /// The address as typed (a name, a name and a port, or a full ws:// or wss:// address) made into one the relay answers at.
    static func address(_ typed: String, path: String) -> URL? {
        var s = typed.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !s.isEmpty else { return nil }
        if s.hasPrefix("https://") { s = "wss://" + s.dropFirst(8) } else if s.hasPrefix("http://") { s = "ws://" + s.dropFirst(7) }
        if !s.contains("://") { s = "ws://" + s }
        while s.hasSuffix("/") { s.removeLast() }
        guard let u = URL(string: s + path), u.host != nil, u.scheme == "ws" || u.scheme == "wss" else { return nil }
        return u
    }

    init(_ url: URL) {
        let params: NWParameters = url.scheme == "wss" ? .tls : .tcp
        let ws = NWProtocolWebSocket.Options()
        ws.autoReplyPing = true
        ws.maximumMessageSize = 4 << 20
        params.defaultProtocolStack.applicationProtocols.insert(ws, at: 0)
        conn = NWConnection(to: .url(url), using: params)
    }

    func open() {
        conn.stateUpdateHandler = { [weak self] state in
            MainActor.assumeIsolated {
                guard let self else { return }
                switch state {
                case .ready:
                    self.onOpen?()
                    self.read()
                    // Keeps the line open through routers that drop quiet connections.
                    let t = Timer(timeInterval: 20, repeats: true) { [weak self] _ in MainActor.assumeIsolated { self?.send(Data(), .ping) {} } }
                    RunLoop.main.add(t, forMode: .common)
                    self.ping = t
                case .failed, .waiting:
                    self.finish(.noRelay)
                case .cancelled: self.finish(nil)
                default: break
                }
            }
        }
        conn.start(queue: .main)
    }

    func shut() {
        guard !closed else { return }
        closed = true
        ping?.invalidate()
        conn.cancel()
    }

    private func finish(_ why: LiveEnd?) {
        guard !closed else { return }
        var why = why
        switch bye {
        case "code": why = .wrongCode
        case "none": why = .gone
        case "ended": why = .hostEnded
        case "taken": why = .taken
        case "full", "busy": why = .full
        default: break
        }
        shut()
        onEnd?(why)
    }

    func send(_ data: Data, _ op: NWProtocolWebSocket.Opcode = .binary, done: @escaping () -> Void) {
        guard !closed else { return }
        let meta = NWProtocolWebSocket.Metadata(opcode: op)
        let context = NWConnection.ContentContext(identifier: "message", metadata: [meta])
        conn.send(content: data, contentContext: context, isComplete: true, completion: .contentProcessed { _ in MainActor.assumeIsolated { done() } })
    }

    func say(_ message: [String: Any]) {
        guard let d = try? JSONSerialization.data(withJSONObject: message) else { return }
        send(d, .text) {}
    }

    private func read() {
        conn.receiveMessage { [weak self] data, context, _, error in
            MainActor.assumeIsolated {
                guard let self, !self.closed else { return }
                let meta = context?.protocolMetadata(definition: NWProtocolWebSocket.definition) as? NWProtocolWebSocket.Metadata
                switch meta?.opcode {
                case .binary: if let data { self.onData?(data) }
                case .text:
                    if let data, let m = try? JSONSerialization.jsonObject(with: data) as? [String: Any] {
                        // The relay says why it is letting go, then lets go: no need to wait for that.
                        if let b = m["bye"] as? String { self.bye = b; self.finish(nil); return } else { self.onText?(m) }
                    }
                case .close: self.finish(nil); return
                default: break
                }
                if error != nil || (data == nil && context == nil) { self.finish(self.bye == nil ? .noRelay : nil); return }
                self.read()
            }
        }
    }
}

/// Someone joining through the relay: their line to the one sharing.
@MainActor
final class GuestRelayWire: LiveWire {
    var onOpen: (() -> Void)?
    var onFrame: ((UInt8, Data) -> Void)?
    var onEnd: ((LiveEnd?) -> Void)?
    private let socket: RelaySocket
    private var seal: LiveSeal

    init(_ url: URL, key: SymmetricKey) {
        socket = RelaySocket(url)
        seal = LiveSeal(key: key, host: false)
    }

    func open() {
        socket.onText = { [weak self] m in if m["ready"] != nil { self?.onOpen?() } }
        socket.onData = { [weak self] d in
            guard let self else { return }
            if let (kind, payload) = self.seal.unlock(d) { self.onFrame?(kind, payload) } else { self.socket.shut(); self.onEnd?(.wrongCode) }
        }
        socket.onEnd = { [weak self] why in self?.onEnd?(why) }
        socket.open()
    }

    func send(_ kind: UInt8, _ payload: Data, done: @escaping () -> Void) {
        guard let d = seal.lock(kind, payload) else { done(); return }
        socket.send(d, done: done)
    }

    func shut() { socket.shut() }
}

/// The one sharing, at the relay: a single connection out, carrying a line to everyone who joined through it.
@MainActor
final class RelayHub {
    var onReady: (() -> Void)?
    var onGuest: ((LiveWire) -> Void)?
    var onEnd: ((LiveEnd?) -> Void)?
    private let socket: RelaySocket
    private let key: SymmetricKey
    private var wires: [UInt32: HostRelayWire] = [:]

    init(_ url: URL, key: SymmetricKey) {
        socket = RelaySocket(url)
        self.key = key
    }

    func open() {
        socket.onText = { [weak self] m in
            guard let self else { return }
            if m["ready"] != nil { self.onReady?() }
            if let n = m["joined"] as? Int {
                let w = HostRelayWire(hub: self, id: UInt32(n), seal: LiveSeal(key: self.key, host: true))
                self.wires[UInt32(n)] = w
                self.onGuest?(w)
            }
            if let n = m["left"] as? Int, let w = self.wires.removeValue(forKey: UInt32(n)) { w.ended(nil) }
        }
        socket.onData = { [weak self] d in
            guard let self, d.count > 4 else { return }
            let s = d.startIndex
            let id = UInt32(d[s]) << 24 | UInt32(d[s + 1]) << 16 | UInt32(d[s + 2]) << 8 | UInt32(d[s + 3])
            self.wires[id]?.arrived(Data(d[(s + 4)...]))
        }
        socket.onEnd = { [weak self] why in
            guard let self else { return }
            let all = self.wires.values
            self.wires = [:]
            for w in all { w.ended(nil) }
            self.onEnd?(why)
        }
        socket.open()
    }

    func shut() { socket.shut() }

    fileprivate func send(_ data: Data, to id: UInt32, done: @escaping () -> Void) {
        var d = Data()
        var n = id.bigEndian
        withUnsafeBytes(of: &n) { d.append(contentsOf: $0) }
        d.append(data)
        socket.send(d, done: done)
    }

    /// Takes someone off the session: a wrong code, or the session is over for them.
    fileprivate func drop(_ id: UInt32, wrongCode: Bool) {
        guard wires.removeValue(forKey: id) != nil else { return }
        socket.say(["kick": Int(id), "why": wrongCode ? "code" : "ended"])
    }
}

@MainActor
final class HostRelayWire: LiveWire {
    var onOpen: (() -> Void)?
    var onFrame: ((UInt8, Data) -> Void)?
    var onEnd: ((LiveEnd?) -> Void)?
    private weak var hub: RelayHub?
    private let id: UInt32
    private var seal: LiveSeal
    private var closed = false

    init(hub: RelayHub, id: UInt32, seal: LiveSeal) {
        self.hub = hub
        self.id = id
        self.seal = seal
    }

    func open() { onOpen?() }

    func send(_ kind: UInt8, _ payload: Data, done: @escaping () -> Void) {
        guard !closed, let hub, let d = seal.lock(kind, payload) else { done(); return }
        hub.send(d, to: id, done: done)
    }

    func shut() {
        guard !closed else { return }
        closed = true
        hub?.drop(id, wrongCode: false)
    }

    fileprivate func arrived(_ data: Data) {
        guard !closed else { return }
        if let (kind, payload) = seal.unlock(data) { onFrame?(kind, payload); return }
        // Whoever this is does not have the secret.
        closed = true
        hub?.drop(id, wrongCode: true)
        onEnd?(.wrongCode)
    }

    fileprivate func ended(_ why: LiveEnd?) {
        guard !closed else { return }
        closed = true
        onEnd?(why)
    }
}
