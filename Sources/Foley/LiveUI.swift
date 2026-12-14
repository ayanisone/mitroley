import AppKit
import SwiftUI

// mitroley. Copyright © 2026 Ayan Mitra. All rights reserved.

/// The colour each person in a shared session is shown in.
enum LiveTint {
    static let colors: [Color] = [
        Color(red: 1.00, green: 0.42, blue: 0.47), Color(red: 0.30, green: 0.78, blue: 0.94), Color(red: 1.00, green: 0.72, blue: 0.28),
        Color(red: 0.55, green: 0.86, blue: 0.45), Color(red: 0.72, green: 0.56, blue: 1.00), Color(red: 1.00, green: 0.55, blue: 0.85),
    ]
    static func color(_ i: Int) -> Color { colors[((i % colors.count) + colors.count) % colors.count] }
}

/// The toolbar button for working on the session with other people, and the panel it opens.
struct LiveButton: View {
    @Environment(Store.self) private var store
    var body: some View {
        @Bindable var store = store
        let live = store.live
        let open = $store.showLive
        // A plain symbol, like the buttons beside it: the toolbar gives those their size, weight and colour itself.
        Button { store.showLive.toggle() } label: {
            if live.on {
                Image(systemName: "person.2.fill").foregroundStyle(Theme.accent)
            } else {
                Image(systemName: "person.2")
            }
        }
        .hint(live.on ? "Shared session: see who is here, or stop" : "Work together: share this session with people on your network, or join theirs")
        .popover(isPresented: open, arrowEdge: .bottom) { LivePanel(open: open).environment(store) }
    }
}

struct LivePanel: View {
    @Environment(Store.self) private var store
    @Binding var open: Bool
    @State private var name = ""
    @State private var code = ""
    @State private var picked: LiveSession.Found?
    @State private var invite = ""
    @State private var relay = ""

    var body: some View {
        let live = store.live
        VStack(alignment: .leading, spacing: 12) {
            switch live.role {
            case .off: start(live)
            case .host: sharing(live)
            case .guest: joined(live)
            }
        }
        .padding(16)
        .frame(width: 320)
        .onAppear { name = live.myName; relay = live.relay; if live.role == .off { live.look() } }
        .onDisappear { live.stopLooking() }
    }

    @ViewBuilder private func start(_ live: LiveSession) -> some View {
        Text("Work Together").font(.system(size: 15, weight: .semibold))
        Text("Several people can edit this session at the same time, on the same Wi-Fi or network. Everyone sees each change as it is made.")
            .font(.system(size: 12)).foregroundStyle(Theme.secondary).fixedSize(horizontal: false, vertical: true)
        HStack(spacing: 8) {
            Text("Your name").font(.system(size: 12)).foregroundStyle(Theme.secondary)
            TextField("Name", text: $name).textFieldStyle(.roundedBorder)
                .onChange(of: name) { _, v in live.myName = v }
        }
        Button("Share This Session") { live.share() }.buttonStyle(PillButtonStyle(prominent: true))
        Divider().opacity(0.4)
        Text("JOIN A SESSION").font(.system(size: 10.5, weight: .semibold)).kerning(0.8).foregroundStyle(Theme.tertiary)
        if live.found.isEmpty {
            Text("Nobody on this network is sharing a session right now.").font(.system(size: 12)).foregroundStyle(Theme.tertiary)
                .fixedSize(horizontal: false, vertical: true)
        } else {
            VStack(spacing: 4) {
                ForEach(live.found) { f in
                    Button { picked = f } label: {
                        HStack {
                            Image(systemName: picked == f ? "largecircle.fill.circle" : "circle").foregroundStyle(picked == f ? Theme.accent : Theme.tertiary)
                            Text(f.name).font(.system(size: 12.5)).lineLimit(1)
                            Spacer()
                        }
                        .padding(.horizontal, 9).frame(height: 30)
                        .background(Theme.raised, in: RoundedRectangle(cornerRadius: 8, style: .continuous))
                        .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                }
            }
            HStack(spacing: 8) {
                TextField("Code", text: $code).textFieldStyle(.roundedBorder).font(.system(size: 13, design: .monospaced))
                    .onChange(of: code) { _, v in if v.count > 6 || v != v.uppercased() { code = String(v.uppercased().prefix(6)) } }
                    .onSubmit { go(live) }
                Button("Join") { go(live) }.buttonStyle(PillButtonStyle(prominent: true))
                    .disabled(code.count != 6 || (picked == nil && live.found.count != 1))
            }
            Text("Ask the person sharing for their six-character code. The session opens as a copy of its own here; nothing already on this Mac is changed.")
                .font(.system(size: 11.5)).foregroundStyle(Theme.tertiary).fixedSize(horizontal: false, vertical: true)
        }
        Divider().opacity(0.4)
        Text("FROM ANOTHER NETWORK").font(.system(size: 10.5, weight: .semibold)).kerning(0.8).foregroundStyle(Theme.tertiary)
        HStack(spacing: 8) {
            TextField("Paste an invite", text: $invite).textFieldStyle(.roundedBorder).font(.system(size: 12, design: .monospaced))
                .onSubmit { live.join(invite: invite) }
            Button("Join") { live.join(invite: invite) }.buttonStyle(PillButtonStyle(prominent: true))
                .disabled(!LiveSession.isInvite(invite))
        }
        HStack(spacing: 8) {
            Text("Relay server").font(.system(size: 12)).foregroundStyle(Theme.secondary)
            TextField("relay.example.com", text: $relay).textFieldStyle(.roundedBorder).font(.system(size: 12))
                .onChange(of: relay) { _, v in live.relay = v }
        }
        Text("A relay server lets people on different networks work together. Set it before you share, and the session gets an invite to send. Edits are locked on each Mac before they leave it, so the relay cannot read them.")
            .font(.system(size: 11.5)).foregroundStyle(Theme.tertiary).fixedSize(horizontal: false, vertical: true)
        if let p = live.problem {
            Label(p, systemImage: "exclamationmark.triangle.fill").font(.system(size: 11.5)).foregroundStyle(Theme.danger)
                .fixedSize(horizontal: false, vertical: true)
        }
    }

    private func go(_ live: LiveSession) {
        guard let f = picked ?? (live.found.count == 1 ? live.found.first : nil), code.count == 6 else { return }
        live.join(f.endpoint, code: code)
    }

    @ViewBuilder private func sharing(_ live: LiveSession) -> some View {
        Text("Sharing This Session").font(.system(size: 15, weight: .semibold))
        HStack {
            Text(live.code).font(.system(size: 26, weight: .semibold, design: .monospaced)).kerning(3).textSelection(.enabled)
            Spacer()
            Button {
                NSPasteboard.general.clearContents()
                NSPasteboard.general.setString(live.code, forType: .string)
            } label: { Image(systemName: "doc.on.doc") }
                .buttonStyle(.plain).foregroundStyle(Theme.secondary).hint("Copy the code")
        }
        .padding(.horizontal, 12).frame(height: 52)
        .background(Theme.raised, in: RoundedRectangle(cornerRadius: 10, style: .continuous))
        Text("Give this code to the people joining. On their Mac they open Work Together, pick your session and type it. They need to be on the same Wi-Fi or network.")
            .font(.system(size: 12)).foregroundStyle(Theme.secondary).fixedSize(horizontal: false, vertical: true)
        if !live.invite.isEmpty {
            Text("FROM ANOTHER NETWORK").font(.system(size: 10.5, weight: .semibold)).kerning(0.8).foregroundStyle(Theme.tertiary)
            HStack {
                Text(live.invite).font(.system(size: 15, weight: .semibold, design: .monospaced)).textSelection(.enabled)
                Spacer()
                Button {
                    NSPasteboard.general.clearContents()
                    NSPasteboard.general.setString(live.fullInvite, forType: .string)
                    store.say("Invite copied. Send it to the people joining.")
                } label: { Label("Copy Invite", systemImage: "doc.on.doc").font(.system(size: 11.5, weight: .medium)) }
                    .buttonStyle(.plain).foregroundStyle(Theme.secondary)
            }
            .padding(.horizontal, 12).frame(height: 40)
            .background(Theme.raised, in: RoundedRectangle(cornerRadius: 10, style: .continuous))
            Text("Copy the invite and send it. They paste it under From Another Network. Anyone with the invite can join, so send it only to the people you mean.")
                .font(.system(size: 12)).foregroundStyle(Theme.secondary).fixedSize(horizontal: false, vertical: true)
        } else if let p = live.relayProblem {
            Label(p, systemImage: "exclamationmark.triangle.fill").font(.system(size: 11.5)).foregroundStyle(Theme.danger)
                .fixedSize(horizontal: false, vertical: true)
        } else if live.relay.isEmpty {
            Text("Only people on this network can join. To let others in from anywhere, stop sharing, add a relay server and share again.")
                .font(.system(size: 11.5)).foregroundStyle(Theme.tertiary).fixedSize(horizontal: false, vertical: true)
        }
        roster(live)
        Button("Stop Sharing") { live.stop() }.buttonStyle(PillButtonStyle())
        Text("Sharing also stops if you open another session in this window.").font(.system(size: 11.5)).foregroundStyle(Theme.tertiary)
            .fixedSize(horizontal: false, vertical: true)
    }

    @ViewBuilder private func joined(_ live: LiveSession) -> some View {
        if live.connecting {
            HStack(spacing: 8) { ProgressView().controlSize(.small); Text("Joining…").font(.system(size: 13)) }
            Button("Cancel") { live.stop() }.buttonStyle(PillButtonStyle())
        } else {
            Text("In a Shared Session").font(.system(size: 15, weight: .semibold))
            roster(live)
            if let f = live.fetching {
                HStack(spacing: 8) {
                    ProgressView().controlSize(.small)
                    Text("Bringing over \(f)").font(.system(size: 12)).foregroundStyle(Theme.secondary).lineLimit(1).truncationMode(.middle)
                }
            }
            Button("Leave Session") { live.stop() }.buttonStyle(PillButtonStyle())
            Text("Your copy of the session stays on this Mac after you leave.").font(.system(size: 11.5)).foregroundStyle(Theme.tertiary)
                .fixedSize(horizontal: false, vertical: true)
        }
    }

    @ViewBuilder private func roster(_ live: LiveSession) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            person(live.myName + " (you)", tint: nil)
            ForEach(live.people) { p in person(p.name, tint: p.tint) }
            if live.people.isEmpty { Text("Nobody else is here yet.").font(.system(size: 12)).foregroundStyle(Theme.tertiary) }
        }
    }

    private func person(_ name: String, tint: Int?) -> some View {
        HStack(spacing: 8) {
            Circle().fill(tint.map(LiveTint.color) ?? Theme.accent).frame(width: 9, height: 9)
            Text(name).font(.system(size: 12.5)).lineLimit(1)
        }
    }
}

/// Where someone else's pointer is on the timeline: a thin line in their colour with their name at the top.
final class LivePointer: NSView {
    private let label = CATextLayer()
    private let plate = CALayer()
    private var shown = ""
    init() {
        super.init(frame: .zero)
        layer = CALayer()
        wantsLayer = true
        layer?.zPosition = 49
        layer?.masksToBounds = false
        let quiet: [String: CAAction] = ["position": NSNull(), "bounds": NSNull(), "backgroundColor": NSNull(), "hidden": NSNull(), "contents": NSNull(), "string": NSNull()]
        layer?.actions = quiet
        plate.actions = quiet
        plate.cornerRadius = 4
        plate.cornerCurve = .continuous
        label.actions = quiet
        label.fontSize = 10
        label.font = NSFont.systemFont(ofSize: 10, weight: .semibold)
        label.foregroundColor = NSColor.black.withAlphaComponent(0.85).cgColor
        label.contentsScale = NSScreen.main?.backingScaleFactor ?? 2
        label.alignmentMode = .center
        layer?.addSublayer(plate)
        plate.addSublayer(label)
    }
    required init?(coder: NSCoder) { fatalError() }
    override var isFlipped: Bool { true }
    override func hitTest(_ point: NSPoint) -> NSView? { nil }

    func show(_ name: String, color: CGColor) {
        if layer?.backgroundColor != color { layer?.backgroundColor = color; plate.backgroundColor = color }
        guard name != shown else { return }
        shown = name
        label.string = name
        let w = ceil((name as NSString).size(withAttributes: [.font: NSFont.systemFont(ofSize: 10, weight: .semibold)]).width) + 10
        plate.frame = CGRect(x: 1.5, y: 2, width: w, height: 15)
        label.frame = CGRect(x: 0, y: 1, width: w, height: 13)
    }
}
