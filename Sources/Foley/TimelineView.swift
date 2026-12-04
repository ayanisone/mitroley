import SwiftUI
import simd
import AppKit

struct TimelineView: View {
    @Environment(Store.self) private var store
    @State private var scroll = TimelineScroll()
    @State private var pinch: (zoom: Double, vzoom: Double, time: Double, x: CGFloat, vertical: Bool, base: CGFloat, y: CGFloat, scrollY: CGFloat, scrollX: CGFloat, pps: Double)?
    private var live: ZoomLive { store.zoomLive }
    @State private var settle: Task<Void, Never>?
    /// Counts gestures, so the tidy-up after one cannot end the next.
    @State private var era = 0
    @State private var fitWidth: CGFloat = 0
    @State private var refit: Task<Void, Never>?
    @State private var lastHeight = 0.0

    var body: some View {
        GeometryReader { geo in
            let visible = max(300, geo.size.width - Metrics.header - 1)
            // Fitting means fitting everything: the film, or the last sound when sound runs on past it.
            let duration = max(1, store.project.extent)
            // The timeline is scaled to the width it last settled at, not the width of this instant: while the window or
            // the side panel is being resized it keeps its scale, and is fitted once when the resizing stops.
            let fit = fitWidth > 0 ? fitWidth : visible
            // Up to four points for every sample of sound, but never a timeline more than three million points wide:
            // wider than that the lanes cost hundreds of megabytes and can stop drawing at all.
            let _ = { store.zoomCap = max(40, min(192_000, 3_000_000 / max(1, store.project.reach)) / max(0.001, Double(fit - 24) / duration)) }()
            let pps = Double(fit - 24) / duration * min(store.zoom, store.zoomCap)
            let _ = { Project.viewFloor = Double(fit) / pps }()
            let contentWidth = CGFloat(store.project.reach * pps) + 24
            let pinned = Metrics.ruler + Metrics.film + Metrics.scene
            let rows = store.project.rows.count + store.project.tracks.reduce(0) { $0 + ($1.lane == nil ? 0 : 1) }
            ZStack(alignment: .topLeading) {
                // One native scroll view for both directions. The ruler strip and the track names float in it.
                TimelineHost(store: store, scroll: scroll, pps: pps, contentWidth: contentWidth, standIn: live.active) { total, x, option, ended in
                    pinched(total: total, at: x, option: option, ended: ended, pps: pps, visible: fit, duration: duration)
                }
                .clipped()
                TimelineCorner()
                    .frame(width: Metrics.header, height: pinned)
                    .background { PanelTint() }
                    .overlay(alignment: .trailing) { Rectangle().fill(Theme.line).frame(width: 1).offset(x: 1) }
            }
            .onChange(of: store.vzoom) { _, _ in store.relayoutTimeline?() }
            .onChange(of: rows) { _, _ in store.relayoutTimeline?() }
            // While a pinch is under way the timeline is drawn in one pass at the zoom the fingers have reached.
            .overlay(alignment: .topLeading) {
                ZoomPreview()
                    .frame(width: visible, height: geo.size.height)
                    .clipped()
                    .padding(.leading, Metrics.header + 1)
            }
            .onChange(of: visible, initial: true) { _, v in
                scroll.width = v
                if fitWidth == 0 { fitWidth = v; return }
                refit?.cancel()
                refit = Task {
                    try? await Task.sleep(nanoseconds: 180_000_000)
                    if !Task.isCancelled { fitWidth = v }
                }
            }
        }
        .environment(scroll)
        .environment(live)
        .background(Theme.panel)
        // The tint chosen for the arrangement, under the panel's own smoked glass.
        .background(Theme.current.bg.opacity(Theme.Look.shared.laneTint))
    }

    /// A pinch reported by the scroll view. Laying out every clip on every tick of a pinch is too slow, so the pinch
    /// drives a one-pass drawing of the timeline (ZoomPreview), and the real timeline is laid out once when it pauses or ends.
    private func pinched(total: CGFloat, at point: CGPoint, option: Bool, ended: Bool, pps: Double, visible: CGFloat, duration: Double) {
        if pinch == nil {
            era += 1
            let x = max(0, point.x - Metrics.header - 1)
            let y = max(0, point.y - (Metrics.ruler + Metrics.film + Metrics.scene))
            // Measured from what is on screen at this instant. Straight after another pinch that is still the pinch
            // drawing, not the real timeline, which may not have been laid out or scrolled into place yet: measuring
            // from the real one then made a quick second pinch jump somewhere else.
            let shownPps = live.active ? live.pps : pps
            let shownX = live.active ? live.x : scroll.x
            let shownY = live.active ? live.y : max(0, scroll.y)
            pinch = (store.zoom, store.vzoom, Double(shownX + x) / shownPps, x, option, 1, y, shownY, shownX, shownPps)
        }
        guard let start = pinch else { return }
        if ended {
            settle?.cancel()
            commitZoom()
            pinch = nil
            return
        }
        let m = Double(total / start.base)
        // A pinch that has collapsed to nothing gives no usable ratio (0 over 0). Skipped, never passed on as a zoom.
        guard m.isFinite, m > 0 else { return }
        if start.vertical {
            // Track height. Drawn in one pass on every step, the same as a pinch in time, and laid out for real once
            // when the fingers pause or lift: laying every lane out on every step is what made this slow and jumpy.
            let target = min(3, max(0.75, start.vzoom * m))
            live.target = target
            // Keep the row under the pointer under the pointer.
            // Only track rows change height (bus rows and automation lanes do not, and tracks stop at a least and a most), so
            // the place is worked out row by row: the same row, the same share of the way down it, before and after.
            // Never past the end of the timeline at the new height: shown past it while pinching, the view snapped back
            // onto the last tracks when the fingers lifted.
            let pinnedHeight = Metrics.ruler + Metrics.film + Metrics.scene
            let furthest = max(0, pinnedHeight + rowOffset(.greatestFiniteMagnitude / 4, from: start.vzoom, to: target, total: true) + Metrics.master + 44 - scroll.height)
            live.y = min(furthest, max(0, rowOffset(start.scrollY + start.y, from: start.vzoom, to: target) - start.y))
            live.pps = start.pps
            live.x = start.scrollX
            live.rows = target
            live.vertical = true
            live.active = true
            // Nothing is laid out until the fingers lift: a pause with the fingers down used to lay the whole timeline
            // out, and the hitch from that made the movement come in steps.
            settle?.cancel()
            return
        }
        let zoom = min(store.zoomCap, max(1, start.zoom * m))
        live.vertical = false
        live.target = zoom
        live.pps = Double(visible - 24) / duration * zoom
        // Keep the moment under the pointer under the pointer.
        // Never past the end of the timeline at the new zoom, for the same reason.
        let widest = max(0, CGFloat(store.project.reach * live.pps) + 24 - scroll.width)
        live.x = min(widest, max(0, CGFloat(start.time * live.pps) - start.x))
        live.y = start.scrollY
        live.active = true
        // Laid out for real only when the fingers lift. Laying the timeline out whenever the fingers paused made the
        // pinch hitch and jump while it was still under way.
        settle?.cancel()
    }

    /// Where a point `y` down the lanes at one track-height factor ends up at another.
    private func rowOffset(_ y: CGFloat, from: Double, to: Double, total: Bool = false) -> CGFloat {
        func height(_ t: Track, _ z: Double) -> CGFloat { min(320, max(46, CGFloat(t.height ?? Double(Metrics.track)) * CGFloat(z))) }
        var before: CGFloat = 0, after: CGFloat = 0
        func pass(_ a: CGFloat, _ b: CGFloat) -> CGFloat? {
            if y < before + a { return after + (y - before) / max(1, a) * b }
            before += a; after += b
            return nil
        }
        for row in store.project.rows {
            switch row {
            case .group:
                if let r = pass(Metrics.group, Metrics.group) { return r }
            case .track(let t):
                if let r = pass(height(t, from), height(t, to)) { return r }
                if t.lane != nil, let r = pass(Metrics.lane, Metrics.lane) { return r }
            }
        }
        // `total`: the height of all the rows at the new factor.
        return total ? after : after + (y - before)
    }

    /// Lays the real timeline out at the zoom the pinch has reached, scrolled to where the drawing was.
    private func commitZoom() {
        guard let start = pinch else { return }
        let target = live.target
        if live.active {
            var want: CGPoint?
            if start.vertical {
                if target > 0 {
                    store.vzoom = target
                    want = CGPoint(x: start.scrollX, y: live.y)
                }
            } else if target >= 1 {
                store.zoom = target
                want = CGPoint(x: live.x, y: start.scrollY)
            }
            if let want { store.scrollTimeline?(want) }
            store.relayoutTimeline?()
            // The drawing stays up until the real timeline has been laid out and scrolled to the same place (or half a
            // second has gone by), so the hand-over never shows it half laid out or somewhere else.
            let mine = era
            Task {
                for _ in 0..<10 {
                    try? await Task.sleep(nanoseconds: 50_000_000)
                    guard let want else { break }
                    if abs(scroll.x - want.x) < 1.5 && abs(scroll.y - want.y) < 1.5 { break }
                }
                // Time for the real timeline to be drawn at the new size underneath before it is uncovered. Uncovered
                // straight away it was blank for a few frames: the dark flash after a pinch.
                try? await Task.sleep(nanoseconds: 160_000_000)
                // A gesture begun since then owns the drawing now.
                guard mine == era, pinch == nil else { return }
                live.active = false
                live.vertical = false
            }
        }
        live.target = 0
    }
}

/// Vertical guide lines behind the tracks: the regular time grid.
struct GridLayer: View {
    @Environment(Store.self) private var store
    @Environment(TimelineScroll.self) private var scroll
    let pps: Double
    static let color = Color(red: 0.42, green: 0.72, blue: 1.0)

    var body: some View {
        if store.showTimeGrid {
            // Drawn for the part of the timeline near the screen, a page at a time, so scrolling does not redraw it.
            let total = CGFloat(store.project.reach * pps) + 24
            let w = scroll.window(start: 0, width: total) ?? (0, min(total, scroll.width))
            let x0 = Double(w.lo)
            let duration = store.project.reach
            let unit = store.gridStep
            Canvas { ctx, size in
                var step = unit
                // Never closer than 7 pt: thin the lines out when zoomed far out.
                var every = 1
                while step * Double(every) * pps < 7 { every *= every == 1 ? 2 : (every == 2 ? 5 : 2); if every > 100000 { break } }
                step *= Double(every)
                let major = max(1, Int((1 / step).rounded()))
                var i = max(0, Int((x0 / pps / step).rounded(.down)))
                while Double(i) * step <= duration + 0.0001 {
                    let x = Double(i) * step * pps - x0
                    if x > size.width { break }
                    let strong = step >= 1 || i % major == 0
                    ctx.fill(Path(CGRect(x: x, y: 0, width: 1, height: size.height)),
                             with: .color(Self.color.opacity(strong ? 0.22 : 0.09)))
                    i += 1
                }
            }
            .frame(width: w.hi - w.lo)
            .offset(x: w.lo)
            .allowsHitTesting(false)
        }
    }
}

// MARK: - Left column

struct TimelineCorner: View {
    @Environment(Store.self) private var store

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: 8) {
                SegmentedPill(options: [(EditMode.slip, "Slip"), (EditMode.snap, "Snap"), (EditMode.grid, "Grid")],
                              selection: store.editMode, segmentWidth: 50, height: 24, size: 11.5) { store.editMode = $0 }
                    .hint("Slip: clips move freely. Snap: clips pull to scenes, other clips and the playhead. Grid: clips lock to the time grid. Hold ⌘ while dragging to move freely in any mode.")
                Spacer(minLength: 0)
                Menu {
                    Toggle("Scene Lines", isOn: Binding(get: { store.showSceneGrid }, set: { store.showSceneGrid = $0 }))
                    Toggle("Time Grid", isOn: Binding(get: { store.showTimeGrid }, set: { store.showTimeGrid = $0 }))
                    Divider()
                    Picker("Grid Size", selection: Binding(get: { store.gridUnit }, set: { store.gridUnit = $0; store.showTimeGrid = true })) {
                        ForEach(GridUnit.allCases) { u in Text(u.title).tag(u) }
                    }
                    Button("Zoom to Fit") { store.zoom = 1 }
                    Picker("Track Height", selection: Binding(get: { store.vzoom }, set: { store.vzoom = $0 })) {
                        Text("Small").tag(0.75); Text("Medium").tag(1.0); Text("Large").tag(1.6); Text("Extra Large").tag(2.4)
                    }
                } label: {
                    Image(systemName: "grid").font(.system(size: 12, weight: .semibold))
                        .foregroundStyle(store.showTimeGrid ? GridLayer.color : Theme.secondary)
                        .frame(width: 22, height: 22)
                }
                .menuStyle(.borderlessButton)
                .menuIndicator(.hidden)
                .fixedSize()
                .hint("Grid lines, grid size, zoom and track height")
            }
            .padding(.horizontal, 12)
            .frame(height: Metrics.ruler + Metrics.film)
            HStack {
                Text("SCENES").font(.system(size: 10, weight: .semibold)).tracking(0.8).foregroundStyle(Theme.tertiary)
                Spacer()
                Button { store.splitScene(at: store.player.time) } label: {
                    Image(systemName: "scissors").font(.system(size: 11, weight: .semibold)).foregroundStyle(Theme.secondary)
                }
                .buttonStyle(PressStyle(scale: 0.88))
                .hint("Split the scene at the playhead (⌘B)")
            }
            .padding(.horizontal, 12)
            .frame(height: Metrics.scene)
            .overlay(alignment: .bottom) { Rectangle().fill(Theme.line).frame(height: 1) }
        }
    }
}

struct TrackHeaders: View {
    @Environment(Store.self) private var store
    /// The track being dragged to a new place, and where it would land.
    @State private var moving: UUID?
    @State private var slot: TrackSlot?

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            ForEach(store.project.rows) { row in
                switch row {
                case .group(let group, _):
                    GroupHeader(group: group)
                case .track(let track):
                    TrackHeader(track: track, moving: moving == track.id,
                                onMove: { y in
                                    moving = track.id
                                    slot = store.trackSlots().min { abs($0.y - y) < abs($1.y - y) }
                                },
                                onDrop: {
                                    if let s = slot { store.moveTrack(track.id, to: s) }
                                    moving = nil
                                    slot = nil
                                })
                    if let param = track.lane {
                        LaneHeader(track: track, param: param)
                    }
                }
            }
            MasterHeader()
            Menu {
                ForEach(TrackKind.allCases) { kind in
                    Button { store.selection = .track(store.addTrack(kind: kind)) } label: {
                        Label(kind.title, systemImage: kind.symbol)
                    }
                }
                Divider()
                Button { store.groupByKind() } label: { Label("Group Tracks by Kind", systemImage: "rectangle.3.group") }
            } label: {
                Label("Add Track", systemImage: "plus")
                    .font(.system(size: 12, weight: .medium))
                    .foregroundStyle(Theme.secondary)
            }
            .menuStyle(.borderlessButton)
            .menuIndicator(.hidden)
            .fixedSize()
            .padding(.horizontal, 12)
            .padding(.vertical, 12)
        }
        .coordinateSpace(.named("trackHeaders"))
        // Where a dragged track will land.
        .overlay(alignment: .topLeading) {
            if let slot {
                Rectangle().fill(Theme.accent).frame(height: 2)
                    .offset(y: slot.y - 1)
                    .allowsHitTesting(false)
            }
        }
    }
}

struct TrackHeader: View {
    @Environment(Store.self) private var store
    @Environment(ZoomLive.self) private var live
    let track: Track
    var moving = false
    /// Called with the pointer's height in the header column while the track is dragged, and once when it is let go.
    var onMove: (CGFloat) -> Void = { _ in }
    var onDrop: () -> Void = {}
    @State private var renaming = false
    @State private var heightStart: Double?
    @State private var dragging = false
    @FocusState private var nameFocused: Bool

    var body: some View {
        let selected = store.selection == .track(track.id)
        HStack(spacing: 9) {
            // No colour bar and no indent: the icon and the volume slider already carry the track's colour, and every
            // track name starts at the same place whether or not the track plays into a bus.
            VStack(alignment: .leading, spacing: 5) {
                HStack(spacing: 6) {
                    Image(systemName: track.kind.symbol)
                        .font(.system(size: 11, weight: .medium))
                        .foregroundStyle(track.kind.color)
                        .frame(width: 14)
                    if renaming {
                        TextField("Name", text: Binding(get: { track.name }, set: { v in
                            store.live { p in if let i = p.trackIndex(track.id) { p.tracks[i].name = v } }
                        }))
                        .textFieldStyle(.plain)
                        .font(.system(size: 12.5, weight: .semibold))
                        .focused($nameFocused)
                        .onSubmit { renaming = false }
                        .onChange(of: nameFocused) { _, on in if !on { renaming = false } }
                        .onAppear { store.beginGesture(); nameFocused = true }
                    } else {
                        Text(track.name)
                            .font(.system(size: 12.5, weight: .semibold))
                            .lineLimit(1)
                            .onTapGesture(count: 2) { renaming = true }
                            .hint("Double-click to rename")
                    }
                    if track.spatial {
                        Image(systemName: "move.3d").font(.system(size: 9, weight: .semibold)).foregroundStyle(Theme.tertiary)
                            .hint("Spatial object")
                    }
                    Spacer(minLength: 2)
                    ChipToggle(label: "M", on: track.mute, tint: Theme.danger) { edit { $0.mute.toggle() } }
                    ChipToggle(label: "S", on: track.solo) { edit { $0.solo.toggle() } }
                }
                HStack(spacing: 8) {
                    Slide(value: track.volume, range: -48...12, tint: track.kind.color, reset: 0, label: Slide.decibels, begin: { store.beginGesture() }) { v in
                        store.live { p in if let i = p.trackIndex(track.id) { p.tracks[i].volume = v } }
                    }
                    // Pan: left and right. On a spatial track it moves the sound's left–right position.
                    Slide(value: track.spatial ? track.position.x : track.pan, range: -1...1, tint: Theme.secondary, reset: 0, label: Slide.side, begin: { store.beginGesture() }) { v in
                        let x = abs(v) < 0.04 ? 0 : v
                        store.live { p in
                            guard let i = p.trackIndex(track.id) else { return }
                            if p.tracks[i].spatial { p.tracks[i].position.x = x } else { p.tracks[i].pan = x }
                        }
                    }
                    .frame(width: 46)
                    .hint("Pan: \(panLabel). Double-click to centre.")
                    TrackMeter(id: track.id, color: track.kind.color)
                }
            }
        }
        .padding(.leading, 8)
        .padding(.trailing, 10)
        .frame(height: live.active && live.vertical ? min(320, max(46, CGFloat(track.height ?? Double(Metrics.track)) * CGFloat(live.rows))) : store.rowHeight(track))
        .background(selected ? Theme.raised : Color.clear)
        .overlay(alignment: .bottom) { Rectangle().fill(Theme.line).frame(height: 1) }
        .contentShape(Rectangle())
        // Selected on the press itself, not when the button comes up and not after waiting to see whether a second
        // click follows (the name's double-click to rename made a plain click wait for that).
        .simultaneousGesture(DragGesture(minimumDistance: 0).onChanged { _ in
            if store.selection != .track(track.id) { store.selection = .track(track.id) }
            // Clicking a track asks to see it: the panel on the right comes back if it was put away.
            if store.sideHidden { store.sideHidden = false }
        })
        // Drag the header up or down to move the track. It starts only after 4 pt of vertical travel,
        // so clicks, renaming and the volume slider keep working.
        .gesture(DragGesture(minimumDistance: 4, coordinateSpace: .named("trackHeaders"))
            .onChanged { g in
                if !dragging {
                    guard abs(g.translation.height) >= 4, abs(g.translation.height) >= abs(g.translation.width) else { return }
                    dragging = true
                }
                onMove(g.location.y)
            }
            .onEnded { _ in
                if dragging { onDrop() }
                dragging = false
            }, including: renaming ? .subviews : .all)
        .opacity(moving ? 0.4 : 1)
        // Drag the bottom edge to make this track taller or shorter.
        .overlay(alignment: .bottom) {
            Rectangle().fill(Color.clear).frame(height: 6).contentShape(Rectangle())
                .onHover { $0 ? NSCursor.resizeUpDown.push() : NSCursor.pop() }
                .gesture(DragGesture(minimumDistance: 1, coordinateSpace: .global)
                    .onChanged { g in
                        if heightStart == nil { heightStart = Double(store.rowHeight(track)) / store.vzoom; store.beginGesture() }
                        let h = min(320, max(46, (heightStart ?? 62) + Double(g.translation.height) / store.vzoom))
                        store.live { p in if let i = p.trackIndex(track.id) { p.tracks[i].height = h } }
                    }
                    .onEnded { _ in heightStart = nil })
        }
        .contextMenu {
            Button("Rename") { renaming = true }
            if track.height != nil { Button("Reset Height") { edit { $0.height = nil } } }
            ForEach(AutoParam.allCases) { p in
                Button("Show \(p.title) Automation") { edit { $0.lane = p } }
            }
            Divider()
            Button("Duplicate Track") { store.duplicateTrack(track.id) }
            Button("Move up") { store.moveTrack(track.id, -1) }.disabled(!store.canMoveTrack(track.id, -1))
            Button("Move down") { store.moveTrack(track.id, 1) }.disabled(!store.canMoveTrack(track.id, 1))
            Menu("Export This Track") {
                Button("With its effects…") { store.exportTrackAsking(track.id, effects: true) }
                Button("Without effects…") { store.exportTrackAsking(track.id, effects: false) }
            }
            Menu("Group") { GroupMenuItems(track: track) }
            Divider()
            Button("Delete Track", role: .destructive) {
                store.selection = .track(track.id)
                store.deleteSelection()
            }
        }
    }

    private var panLabel: String {
        let v = track.spatial ? track.position.x : track.pan
        return abs(v) < 0.005 ? "centre" : String(format: "%@ %.0f", v < 0 ? "left" : "right", abs(v) * 100)
    }

    private func edit(_ change: @escaping (inout Track) -> Void) {
        store.mutate { p in if let i = p.trackIndex(track.id) { change(&p.tracks[i]) } }
    }
}

/// Reads its level on its own so meters do not redraw the timeline.
struct TrackMeter: View {
    @Environment(Store.self) private var store
    let id: UUID
    let color: Color
    var body: some View {
        let level = store.player.trackLevels[id] ?? 0
        let u = min(1, max(0, (linearToDb(Double(level)) + 54) / 54))
        ZStack(alignment: .leading) {
            Capsule().fill(Color.white.opacity(0.08))
            Capsule().fill(color.opacity(0.9)).frame(width: 36 * u)
        }
        .frame(width: 36, height: 3)
    }
}

struct LaneHeader: View {
    @Environment(Store.self) private var store
    let track: Track
    let param: AutoParam
    var body: some View {
        HStack(spacing: 6) {
            Menu {
                ForEach(AutoParam.allCases) { p in
                    Button(p.title) { store.mutate { pr in if let i = pr.trackIndex(track.id) { pr.tracks[i].lane = p } } }
                }
            } label: {
                Text(param.title).font(.system(size: 11, weight: .medium)).foregroundStyle(Theme.secondary)
            }
            .menuStyle(.borderlessButton)
            .fixedSize()
            Spacer()
            if !track.keys(param).isEmpty {
                Button("Clear") {
                    store.mutate { p in if let i = p.trackIndex(track.id) { p.tracks[i].automation[param.rawValue] = nil } }
                }
                .buttonStyle(.plain)
                .font(.system(size: 10.5, weight: .medium))
                .foregroundStyle(Theme.tertiary)
            }
            Button {
                store.mutate { p in if let i = p.trackIndex(track.id) { p.tracks[i].lane = nil } }
            } label: {
                Image(systemName: "xmark").font(.system(size: 9, weight: .bold)).foregroundStyle(Theme.tertiary)
            }
            .buttonStyle(PressStyle(scale: 0.85))
        }
        .padding(.leading, 20)
        .padding(.trailing, 10)
        .frame(height: Metrics.lane)
        .background(Color.black.opacity(0.18))
        .overlay(alignment: .bottom) { Rectangle().fill(Theme.line).frame(height: 1) }
    }
}

// MARK: - Ruler, filmstrip, playhead

struct RulerView: View {
    @Environment(Store.self) private var store
    let pps: Double
    @State private var drag: RulerDrag?
    @State private var pointer = RulerPointer()

    /// What a drag on the ruler does, decided when it starts.
    private enum RulerDrag {
        case scrub, command
        case mark(Double)
        case edge(fixed: Double)
        case move(offset: Double, length: Double)
    }

    /// Where the pointer last hovered, for the context menu. A plain class so hovering does not redraw the ruler.
    private final class RulerPointer { var x: CGFloat = 0 }

    var body: some View {
        SlicedCanvas(start: 0, width: CGFloat(store.project.reach * pps) + 24) { ctx, size, near in
            let steps: [Double] = [0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300]
            let step = steps.first { $0 * pps >= 64 } ?? 600
            if let r = store.project.loopRange {
                // The loop region: bright while looping is on, faint while it is off.
                let on = store.player.loop
                let band = CGRect(x: r.lowerBound * pps, y: 0, width: (r.upperBound - r.lowerBound) * pps, height: size.height)
                ctx.fill(Path(band), with: .color(Theme.accent.opacity(on ? 0.28 : 0.1)))
                ctx.fill(Path(CGRect(x: band.minX, y: 0, width: band.width, height: 2)), with: .color(Theme.accent.opacity(on ? 1 : 0.4)))
            }
            var t = max(0, (Double(near.lowerBound) / pps / step).rounded(.down) - 1) * step
            while t <= store.project.reach + 0.001 {
                let x = t * pps
                if x > Double(near.upperBound) { break }
                ctx.fill(Path(CGRect(x: x, y: size.height - 7, width: 1, height: 7)), with: .color(.white.opacity(0.25)))
                let label = step < 1 ? String(format: "%d:%04.1f", Int(t) / 60, t.truncatingRemainder(dividingBy: 60))
                                     : String(format: "%d:%02d", Int(t) / 60, Int(t) % 60)
                ctx.draw(Text(label).font(.system(size: 9.5, weight: .medium).monospacedDigit()).foregroundColor(.white.opacity(0.45)),
                         at: CGPoint(x: x + 4, y: size.height / 2 - 2), anchor: .leading)
                for k in 1..<4 {
                    let mx = (t + step * Double(k) / 4) * pps
                    ctx.fill(Path(CGRect(x: mx, y: size.height - 3, width: 1, height: 3)), with: .color(.white.opacity(0.14)))
                }
                t += step
            }
            if let p = store.loopPending {
                // A loop start waiting for its end: a line with a small flag.
                let x = p * pps
                ctx.fill(Path(CGRect(x: x - 1, y: 0, width: 2, height: size.height)), with: .color(Theme.accent))
                var flag = Path()
                flag.move(to: CGPoint(x: x + 1, y: 0))
                flag.addLine(to: CGPoint(x: x + 8, y: 3.5))
                flag.addLine(to: CGPoint(x: x + 1, y: 7))
                flag.closeSubpath()
                ctx.fill(flag, with: .color(Theme.accent))
            }
        }
        .frame(height: Metrics.ruler)
        .contentShape(Rectangle())
        .onContinuousHover { phase in
            switch phase {
            case .active(let p):
                pointer.x = p.x
                (edge(near: p.x) != nil ? NSCursor.resizeLeftRight : NSCursor.arrow).set()
            case .ended: NSCursor.arrow.set()
            }
        }
        // Drag moves the playhead, Shift-drag marks a loop, a loop edge resizes it, ⌥-drag inside it moves it; ⌘-click twice sets one.
        .gesture(DragGesture(minimumDistance: 0)
            .onChanged { g in
                let t = time(g.location.x)
                if drag == nil { drag = begin(at: g.startLocation.x) }
                switch drag {
                case .mark(let a):
                    store.setLoop(min(a, t), max(a, t))
                case .edge(let fixed):
                    var lo = min(fixed, t), hi = max(fixed, t)
                    if hi - lo < 0.05 { if t >= fixed { hi = lo + 0.05 } else { lo = hi - 0.05 } }
                    let duration = store.project.reach
                    lo = max(0, lo); hi = min(duration, hi)
                    store.live { $0.loopStart = lo; $0.loopEnd = hi }
                case .move(let offset, let length):
                    let lo = min(max(0, t - offset), max(0, store.project.reach - length))
                    store.live { $0.loopStart = lo; $0.loopEnd = lo + length }
                case .scrub:
                    store.player.seek(t)
                case .command, nil:
                    break
                }
            }
            .onEnded { g in
                switch drag {
                case .mark:
                    if store.project.loopRange == nil { store.clearLoop() }
                case .command:
                    if hypot(g.translation.width, g.translation.height) < 3 { commandClick(at: g.startLocation.x) }
                default:
                    break
                }
                drag = nil
            })
        .hint("Drag to move the playhead. ⌘-click twice, or Shift-drag, to set a loop. Drag a loop edge to resize it, ⌥-drag to move it.")
        .contextMenu {
            Button("Set Loop Start Here") { setEdge(time(pointer.x), start: true) }
            Button("Set Loop End Here") { setEdge(time(pointer.x), start: false) }
            Divider()
            Button("Loop Selection") { store.loopSelection() }
            Button("Clear Loop Region") { store.clearLoop() }.disabled(store.project.loopRange == nil)
        }
    }

    private func time(_ x: CGFloat) -> Double { min(store.project.reach, max(0, Double(x) / pps)) }

    /// The loop edge within 6 px of `x`, as the edge that stays put while dragging.
    private func edge(near x: CGFloat) -> Double? {
        guard let r = store.project.loopRange else { return nil }
        let dl = abs(Double(x) - r.lowerBound * pps), du = abs(Double(x) - r.upperBound * pps)
        guard min(dl, du) <= 6 else { return nil }
        return dl <= du ? r.upperBound : r.lowerBound
    }

    private func begin(at x: CGFloat) -> RulerDrag {
        let mods = NSEvent.modifierFlags
        let t = time(x)
        if mods.contains(.command) { return .command }
        if mods.contains(.shift) { store.loopPending = nil; return .mark(t) }
        if mods.contains(.option), let r = store.project.loopRange, r.contains(t) {
            return .move(offset: t - r.lowerBound, length: r.upperBound - r.lowerBound)
        }
        if let fixed = edge(near: x) { return .edge(fixed: fixed) }
        return .scrub
    }

    /// First ⌘-click marks a loop start; the second sets the loop. A second click on the mark cancels it.
    private func commandClick(at x: CGFloat) {
        let t = time(x)
        guard let p = store.loopPending else { store.loopPending = t; return }
        store.loopPending = nil
        if abs(t - p) * pps <= 4 { return }
        setLoop(min(p, t), max(p, t))
    }

    /// From the context menu: moves one edge of the loop, or starts or finishes one.
    private func setEdge(_ t: Double, start: Bool) {
        if let p = store.loopPending {
            if start { store.loopPending = t } else { store.loopPending = nil; setLoop(min(p, t), max(p, t)) }
        } else if let r = store.project.loopRange {
            let other = start ? r.upperBound : r.lowerBound
            setLoop(min(other, t), max(other, t))
        } else if start {
            store.loopPending = t
        } else {
            let from = store.player.time
            setLoop(min(from, t), max(from, t))
        }
    }

    private func setLoop(_ a: Double, _ b: Double) {
        let duration = store.project.reach
        let lo = min(a, max(0, duration - 0.05))
        store.setLoop(lo, max(b, lo + 0.05))
        store.player.loop = true
    }
}

/// Dragging anywhere on the ruler or filmstrip moves the playhead with the pointer.
@MainActor
func scrub(_ store: Store, _ pps: Double) -> some Gesture {
    DragGesture(minimumDistance: 0).onChanged { g in
        store.player.seek(Double(g.location.x) / pps)
    }
}

struct FilmstripView: View {
    @Environment(Store.self) private var store
    let pps: Double
    var body: some View {
        let frames = store.filmstrip
        let width = CGFloat((store.project.video?.duration ?? store.project.duration) * pps)
        HStack(spacing: 0) {
            if frames.isEmpty {
                Rectangle().fill(Theme.lane)
            } else {
                ForEach(frames.indices, id: \.self) { i in
                    Image(nsImage: frames[i])
                        .resizable()
                        .aspectRatio(contentMode: .fill)
                        .frame(width: width / CGFloat(frames.count), height: Metrics.film)
                        .clipped()
                }
            }
        }
        .frame(width: max(1, width), height: Metrics.film, alignment: .leading)
        .opacity(0.8)
        .contentShape(Rectangle())
        .gesture(scrub(store, pps))
        // Clicking the filmstrip also brings up the session's settings.
        .simultaneousGesture(TapGesture().onEnded { store.showSession() })
    }
}

struct PlayheadView: View {
    @Environment(Store.self) private var store
    let pps: Double
    var handle = true
    var body: some View {
        Rectangle()
            .fill(Theme.accent)
            .frame(width: 1.5)
            .overlay(alignment: .top) {
                if handle {
                    RoundedRectangle(cornerRadius: 2.5, style: .continuous)
                        .fill(Theme.accent)
                        .frame(width: 11, height: 13)
                }
            }
            .offset(x: CGFloat(store.player.time * pps) - 0.75)
            .allowsHitTesting(false)
    }
}

// MARK: - Scenes

struct SceneLane: View {
    @Environment(Store.self) private var store
    let pps: Double

    var body: some View {
        let scenes = store.project.scenes.sorted { $0.start < $1.start }
        ZStack(alignment: .topLeading) {
            Rectangle().fill(Color.black.opacity(0.2))
            if scenes.isEmpty {
                Text("No scenes yet. Import a video, or split at the playhead with ⌘B.")
                    .font(.system(size: 11))
                    .foregroundStyle(Theme.tertiary)
                    .padding(.leading, 10)
                    .frame(height: Metrics.scene)
            }
            ForEach(Array(scenes.enumerated()), id: \.element.id) { i, scene in
                SceneBlock(scene: scene, next: i + 1 < scenes.count ? scenes[i + 1] : nil,
                           previous: i > 0 ? scenes[i - 1] : nil, pps: pps)
            }
        }
        .frame(height: Metrics.scene)
        .overlay(alignment: .bottom) { Rectangle().fill(Theme.line).frame(height: 1) }
    }
}

struct SceneBlock: View {
    @Environment(Store.self) private var store
    let scene: SceneRegion
    let next: SceneRegion?
    let previous: SceneRegion?
    let pps: Double
    @State private var origin: Double?

    var body: some View {
        let space = store.project.space(scene.spaceID)
        let color = space?.color ?? Color.white.opacity(0.35)
        let prevColor = previous.flatMap { store.project.space($0.spaceID)?.color } ?? Color.white.opacity(0.35)
        let selected = store.selection == .scene(scene.id)
        let width = max(2, CGFloat((scene.end - scene.start) * pps) - 1)
        // The crossfade into this scene, drawn as a blend from the previous scene's colour.
        let blend = previous == nil ? 0 : min(width * 0.6, CGFloat(scene.transition * pps) / 2)

        ZStack(alignment: .leading) {
            RoundedRectangle(cornerRadius: 5, style: .continuous)
                .fill(color.opacity(selected ? 0.5 : 0.26))
            if blend > 3 {
                LinearGradient(colors: [prevColor.opacity(0.45), prevColor.opacity(0)], startPoint: .leading, endPoint: .trailing)
                    .frame(width: blend)
                    .clipShape(RoundedRectangle(cornerRadius: 5, style: .continuous))
            }
            HStack(spacing: 5) {
                Circle().fill(color).frame(width: 6, height: 6)
                if let status = scene.status {
                    Text(status == "new" ? "NEW" : "LONGER")
                        .font(.system(size: 8.5, weight: .bold)).tracking(0.4)
                        .foregroundStyle(Color.black.opacity(0.85))
                        .padding(.horizontal, 4).frame(height: 13)
                        .background(Theme.accent, in: Capsule())
                }
                Text(scene.name).font(.system(size: 11, weight: .semibold)).lineLimit(1)
                if let space, width > 150 {
                    Text(space.name).font(.system(size: 10.5)).foregroundStyle(Theme.secondary).lineLimit(1)
                }
            }
            .padding(.leading, 7)
            .frame(width: width, alignment: .leading)
            .clipped()
            RoundedRectangle(cornerRadius: 5, style: .continuous)
                .strokeBorder(selected ? Color.white.opacity(0.85) : Color.clear, lineWidth: 1)
        }
        .frame(width: width, height: Metrics.scene - 6)
        .contentShape(Rectangle())
        .onTapGesture { store.selection = .scene(scene.id) }
        .overlay(alignment: .trailing) {
            if next != nil {
                Rectangle().fill(Color.clear).frame(width: 9).contentShape(Rectangle())
                    .onHover { $0 ? NSCursor.resizeLeftRight.push() : NSCursor.pop() }
                    .gesture(DragGesture(minimumDistance: 0)
                        .onChanged { g in
                            if origin == nil { origin = scene.end; store.beginGesture() }
                            guard let origin, let next else { return }
                            var t = origin + Double(g.translation.width) / pps
                            t = min(next.end - 0.1, max(scene.start + 0.1, t))
                            if abs(t - store.player.time) * pps < 7, t != store.player.time { t = store.player.time; Haptics.snap() }
                            store.live { p in
                                if let i = p.scenes.firstIndex(where: { $0.id == scene.id }) { p.scenes[i].end = t }
                                if let j = p.scenes.firstIndex(where: { $0.id == next.id }) { p.scenes[j].start = t }
                            }
                        }
                        .onEnded { _ in origin = nil })
                    .offset(x: 4)
            }
        }
        .offset(x: CGFloat(scene.start * pps), y: 3)
        .contextMenu {
            Button("Split at Playhead") { store.splitScene(at: store.player.time) }
            if scene.status != nil {
                Button("Mark as Done") { store.mutate { p in if let i = p.scenes.firstIndex(where: { $0.id == scene.id }) { p.scenes[i].status = nil } } }
            }
            Button("Delete Scene", role: .destructive) { store.deleteScene(scene.id) }
        }
    }
}

// MARK: - Track lane and clips

struct TrackLane: View {
    @Environment(Store.self) private var store
    let track: Track
    let pps: Double
    @State private var dropAt: Double?

    var body: some View {
        ZStack(alignment: .topLeading) {
            Rectangle()
                .fill(store.dropTrack == track.id ? track.kind.color.opacity(0.12) : dropAt != nil ? track.kind.color.opacity(0.05) : (store.selection == .track(track.id) ? Color.white.opacity(0.045) : Theme.lane))
                .contentShape(Rectangle())
                .gesture(DragGesture(minimumDistance: 0)
                    .onChanged { g in
                        guard store.tool == .marquee else { return }
                        let limit = store.project.reach
                        store.marquee = Marquee(track: track.id, start: min(limit, max(0, Double(g.startLocation.x) / pps)),
                                                end: min(limit, max(0, Double(g.location.x) / pps)))
                    }
                    .onEnded { g in
                        switch store.tool {
                        case .marquee:
                            if abs(g.translation.width) < 3 { store.marquee = nil }
                        case .mute: store.toggleTrack(track.id, solo: false)
                        case .solo: store.toggleTrack(track.id, solo: true)
                        default:
                            guard abs(g.translation.width) < 4, abs(g.translation.height) < 4 else { return }
                            store.selection = .track(track.id)
                            store.player.seek(Double(g.location.x) / pps)
                        }
                    })
            // Scene boundaries carried down as guides.
            SlicedCanvas(start: 0, width: CGFloat(store.project.reach * pps) + 24) { ctx, size, _ in
                if store.showSceneGrid {
                    for s in store.project.scenes where s.start > 0.01 {
                        ctx.fill(Path(CGRect(x: s.start * pps, y: 0, width: 1, height: size.height)), with: .color(.white.opacity(0.1)))
                    }
                }
                if store.tapTrack == track.id {
                    for t in store.taps {
                        ctx.fill(Path(roundedRect: CGRect(x: t * pps - 1, y: 8, width: 2, height: size.height - 16), cornerRadius: 1), with: .color(Theme.accent))
                    }
                }
            }
            .allowsHitTesting(false)
            ForEach(track.clips) { clip in
                ClipView(clip: clip, track: track, pps: pps)
            }
            ForEach(track.crossfades()) { x in
                CrossfadeView(fade: x, track: track, pps: pps)
            }
            if let m = store.marquee, m.track == track.id {
                let a = min(m.start, m.end), b = max(m.start, m.end)
                Rectangle().fill(Color.white.opacity(0.16))
                    .overlay(Rectangle().strokeBorder(Color.white.opacity(0.8), style: StrokeStyle(lineWidth: 1, dash: [4, 3])))
                    .frame(width: max(1, CGFloat((b - a) * pps)))
                    .offset(x: CGFloat(a * pps))
                    .allowsHitTesting(false)
            }
        }
        .frame(height: store.rowHeight(track))
        .overlay(alignment: .bottom) { Rectangle().fill(Theme.line).frame(height: 1) }
        // Where a dragged sound will land: its own length drawn at the pointer, with the time it starts at.
        .overlay(alignment: .topLeading) {
            if let t = dropAt {
                let length = store.library.dragged?.duration
                ZStack(alignment: .topLeading) {
                    RoundedRectangle(cornerRadius: 5, style: .continuous)
                        .fill(track.kind.color.opacity(0.28))
                        .overlay(RoundedRectangle(cornerRadius: 5, style: .continuous).strokeBorder(track.kind.color, lineWidth: 1.5))
                        .frame(width: max(3, CGFloat((length ?? 0) * pps)))
                        .padding(.vertical, 3)
                    Text(timecode(t, fps: store.project.fps))
                        .font(.system(size: 10.5, weight: .semibold).monospacedDigit()).foregroundStyle(.white)
                        .padding(.horizontal, 5).frame(height: 16)
                        .background(Color.black.opacity(0.75), in: RoundedRectangle(cornerRadius: 4, style: .continuous))
                        .fixedSize()
                        .offset(x: 5, y: 6)
                }
                .offset(x: CGFloat(t * pps))
                .allowsHitTesting(false)
            }
        }
        .onDrop(of: [.fileURL], delegate: LaneDrop(store: store, track: track.id, pps: pps, at: $dropAt))
    }
}

/// Where two clips overlap: A's fade-out and B's fade-in drawn as an X. Drag an edge to change its length, the middle to move it.
struct CrossfadeView: View {
    @Environment(Store.self) private var store
    let fade: Crossfade
    let track: Track
    let pps: Double

    private enum Mode { case left, right, slide }
    @State private var origin: Crossfade?
    @State private var mode = Mode.slide
    @State private var moved = false

    private var width: CGFloat { max(1, CGFloat(fade.length * pps)) }
    private var height: CGFloat { store.rowHeight(track) - 8 }
    private var edge: CGFloat { min(6, width / 3) }

    var body: some View {
        ZStack {
            RoundedRectangle(cornerRadius: 4, style: .continuous).fill(Color.black.opacity(0.45))
            Canvas { ctx, size in
                let w = size.width, h = size.height
                // Positions are in seconds from the overlap's start, so each curve is drawn as it is heard.
                let a = fade.a, b = fade.b
                let aFade = CGFloat(a.fadeOut * pps), bFade = CGFloat(b.fadeIn * pps)
                let aEnd = CGFloat((a.end - fade.start) * pps)
                let out = FadeCurves.curve(from: 0, to: w, height: h) { x in
                    let left = aEnd - x
                    return aFade > 0 && left < aFade ? a.outShape.gain(Float(left / aFade)) : 1
                }
                let into = FadeCurves.curve(from: 0, to: w, height: h) { x in
                    bFade > 0 && x < bFade ? b.inShape.gain(Float(x / bFade)) : 1
                }
                ctx.stroke(out, with: .color(.white.opacity(0.9)), lineWidth: 1.25)
                ctx.stroke(into, with: .color(.white.opacity(0.9)), lineWidth: 1.25)
            }
            .clipShape(RoundedRectangle(cornerRadius: 4, style: .continuous))
            .allowsHitTesting(false)
            RoundedRectangle(cornerRadius: 4, style: .continuous).strokeBorder(Color.white.opacity(0.5), lineWidth: 0.75)
        }
        .frame(width: width, height: height)
        .contentShape(Rectangle())
        .gesture(drag)
        .onContinuousHover { phase in
            switch phase {
            case .active(let p): (p.x <= edge || p.x >= width - edge ? NSCursor.resizeLeftRight : NSCursor.arrow).set()
            case .ended: NSCursor.arrow.set()
            }
        }
        .hint("Crossfade: drag an edge to change its length, the middle to move it, up or down to bend the curves")
        .offset(x: CGFloat(fade.start * pps), y: 4)
        .contextMenu {
            Menu("Shape") {
                ForEach([FadeShape.equalPower, .linear, .sCurve]) { s in
                    Button { store.setCrossfadeShape(a: fade.a.id, b: fade.b.id, shape: s) } label: {
                        let title = s == .linear ? "Equal gain (linear)" : s.title
                        if fade.a.outShape == s && fade.b.inShape == s { Label(title, systemImage: "checkmark") } else { Text(title) }
                    }
                }
            }
            Button("Remove Crossfade") { store.removeCrossfade(a: fade.a.id, b: fade.b.id) }
        }
    }

    /// Left edge moves B's start, right edge moves A's end, the middle moves both. Fades always match the overlap.
    private var drag: some Gesture {
        DragGesture(minimumDistance: 0, coordinateSpace: .named("lanes"))
            .onChanged { g in
                if origin == nil {
                    origin = fade
                    moved = false
                    let x = g.startLocation.x - CGFloat(fade.start * pps)
                    mode = x <= edge ? .left : x >= width - edge ? .right : .slide
                }
                guard let o = origin else { return }
                if !moved {
                    guard max(abs(g.translation.width), abs(g.translation.height)) > 2 else { return }
                    moved = true
                    store.beginGesture()
                }
                let dt = Double(g.translation.width) / pps
                // Up and down bends both curves together.
                let bent = o.a.outShape.bent(by: -g.translation.height)
                let lo = min(o.start, o.earliestStart), hi = max(o.end, o.latestEnd)
                var s = o.start, e = o.end
                switch mode {
                case .left: s = min(o.end - 0.005, max(lo, o.start + dt))
                case .right: e = min(hi, max(o.start + 0.005, o.end + dt))
                case .slide:
                    let d = min(hi - o.end, max(lo - o.start, dt))
                    s = o.start + d
                    e = o.end + d
                }
                var pair = o.applied(bStart: s, aEnd: e)
                if bent != o.a.outShape {
                    pair.a.fadeOutShape = bent == .equalPower ? nil : bent
                    pair.b.fadeInShape = bent == .equalPower ? nil : bent
                }
                store.live { p in Store.put(pair, in: &p) }
            }
            .onEnded { _ in origin = nil }
    }
}

struct ClipView: View {
    @Environment(Store.self) private var store
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    let clip: Clip
    let track: Track
    let pps: Double

    private enum Mode { case move, left, right, fadeIn, fadeOut, gain, tool }
    @State private var origin: Clip?
    @State private var mode = Mode.move
    @State private var moved = false
    @State private var snapped: Double?
    @State private var cut: Double?
    /// Option was held when the right edge was grabbed: the drag stretches the sound, it does not trim it.
    @State private var stretching = false
    /// Where the cut tool's guide line is, inside the clip.
    @State private var cutX: CGFloat?
    @State private var hovering = false

    private var selected: Bool { store.selection == .clip(clip.id) }
    private var width: CGFloat { max(4, CGFloat(clip.duration * pps)) }
    private var height: CGFloat { store.rowHeight(track) - 8 }
    private var showsHandles: Bool { width > 40 }
    private var fadeInHandleX: CGFloat { min(width - 5, max(5, CGFloat(clip.fadeIn * pps))) }
    private var fadeOutHandleX: CGFloat { min(width - 5, max(5, width - CGFloat(clip.fadeOut * pps))) }

    /// The fade handle under a point inside the clip, if any. Handles win over the trim edges.
    private func fadeHandle(at x: CGFloat, _ y: CGFloat) -> Mode? {
        guard showsHandles, y < 14 else { return nil }
        let dIn = abs(x - fadeInHandleX), dOut = abs(x - fadeOutHandleX)
        guard min(dIn, dOut) < 9 else { return nil }
        return dIn <= dOut ? .fadeIn : .fadeOut
    }

    var body: some View {
        let color = track.kind.color
        ZStack(alignment: .topLeading) {
            RoundedRectangle(cornerRadius: 6, style: .continuous)
                .fill(color.opacity(clip.takes.isEmpty ? (selected ? 0.2 : 0.08) : (selected ? 0.4 : 0.24)))
            // With coloured waveforms the body under the title is dark, as in FL Studio, so the colours read bright and
            // the grid does not show through the sound.
            if WaveCanvas.colourMode != 0, !clip.takes.isEmpty {
                UnevenRoundedRectangle(bottomLeadingRadius: 6, bottomTrailingRadius: 6, style: .continuous)
                    .fill(Color.black.opacity(0.62))
                    .padding(.top, 14)
                    .allowsHitTesting(false)
            }
            WaveformView(clip: clip, url: clip.take.map { store.url(for: $0) }, color: color, pps: pps)
                .padding(.top, 15)
                .padding(.bottom, 3)
            FadeCurves(clip: clip, pps: pps)
                .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
            HStack(spacing: 5) {
                if clip.pending > 0 {
                    ProgressView().controlSize(.mini)
                }
                Text(clip.pending > 0 && clip.takes.isEmpty ? "Generating…" : clip.name)
                    .font(.system(size: 10.5, weight: .semibold))
                    .lineLimit(1)
                Spacer(minLength: 0)
                if clip.takes.count > 1 {
                    Text("\(clip.activeTake + 1)/\(clip.takes.count)")
                        .font(.system(size: 9, weight: .bold, design: .rounded).monospacedDigit())
                        .padding(.horizontal, 4)
                        .background(Color.black.opacity(0.3), in: Capsule())
                }
                if clip.loop {
                    Image(systemName: "repeat").font(.system(size: 8, weight: .bold))
                }
            }
            .foregroundStyle(.white.opacity(0.92))
            .padding(.horizontal, 6)
            .frame(width: width, height: 15, alignment: .leading)
            .clipped()
            if clip.error != nil && clip.takes.isEmpty {
                Image(systemName: "exclamationmark.triangle.fill").font(.system(size: 11)).foregroundStyle(Theme.danger)
                    .frame(width: width, height: height)
            }
            RoundedRectangle(cornerRadius: 6, style: .continuous)
                .strokeBorder(selected ? Color.white.opacity(0.9) : color.opacity(clip.takes.isEmpty ? 0.9 : 0.55),
                              style: StrokeStyle(lineWidth: selected ? 1.5 : 0.75, dash: clip.takes.isEmpty ? [4, 3] : []))
            if (hovering || selected) && showsHandles {
                fadeHandle(x: fadeInHandleX)
                fadeHandle(x: fadeOutHandleX)
            }
        }
        .frame(width: width, height: height)
        .opacity(clip.muted == true ? 0.32 : 1)
        .overlay(alignment: .topTrailing) {
            if clip.muted == true {
                Image(systemName: "speaker.slash.fill").font(.system(size: 9, weight: .bold)).foregroundStyle(.white.opacity(0.9)).padding(4)
            } else if store.tool == .gain, selected, abs(clip.gain) > 0.01 || origin != nil {
                Text(String(format: "%+.1f dB", clip.gain)).font(.system(size: 9.5, weight: .bold).monospacedDigit())
                    .padding(.horizontal, 5).padding(.vertical, 2).background(Color.black.opacity(0.55), in: Capsule()).padding(3)
            }
        }
        .contentShape(Rectangle())
        .gesture(drag)
        .onContinuousHover { phase in
            switch phase {
            case .active(let p):
                hovering = true
                if store.tool == .scissors {
                    cutX = p.x
                    store.cutHover = (clip.id, clip.start + Double(p.x) / pps)
                } else if cutX != nil { cutX = nil; store.cutHover = nil }
                (fadeHandle(at: p.x, p.y) != nil ? NSCursor.pointingHand : p.x < 7 || p.x > width - 7 ? NSCursor.resizeLeftRight : NSCursor.arrow).set()
            case .ended:
                hovering = false
                if cutX != nil { cutX = nil }
                if store.cutHover?.clip == clip.id { store.cutHover = nil }
                NSCursor.arrow.set()
            }
        }
        // The cut tool's guide: where a click will split the clip. A right click removes the shorter side instead.
        .overlay(alignment: .topLeading) {
            if let cutX, store.tool == .scissors {
                Rectangle().fill(Color(red: 0.35, green: 0.62, blue: 1.0))
                    .frame(width: 1.5, height: height)
                    .shadow(color: .black.opacity(0.5), radius: 1)
                    .offset(x: cutX - 0.75)
                    .allowsHitTesting(false)
            }
        }
        .offset(x: CGFloat(clip.start * pps), y: 4)
        .animation(Motion.quick(reduceMotion), value: selected)
        .contextMenu {
            if clip.takes.count > 1 {
                ForEach(clip.takes.indices, id: \.self) { i in
                    Button("Take \(i + 1)") { edit { $0.activeTake = i } }
                }
                Divider()
            }
            Button(clip.loop ? "Stop Looping" : "Loop to Fill") { edit { $0.loop.toggle() } }
            Button("Duplicate") { store.selection = .clip(clip.id); store.duplicateClip() }
            // Not disabled by the playhead's position: reading it here would redraw every clip on every frame of playback.
            Button("Split at Playhead") { store.splitClip(clip.id) }
            Button(clip.muted == true ? "Unmute Clip" : "Mute Clip") { store.toggleClipMute(clip.id) }
            Button("Download Sound…") { store.downloadClipAsking(clip.id) }.disabled(clip.take == nil)
            Button("Split into Stems…") { Panels.clipStems(store, clip.id) }.disabled(clip.take == nil)
            Button("Isolate the Voice…") { Panels.clipVoice(store, clip.id) }.disabled(clip.take == nil)
            Button("Crossfade with Neighbour") { store.crossfade(clip.id) }
                .disabled(track.crossfadePartner(of: clip.id) == nil)
            Menu("Fade In") {
                ForEach(FadeShape.allCases) { s in
                    Button { edit { $0.fadeInShape = s == .equalPower ? nil : s } } label: {
                        if clip.inShape == s { Label(s.title, systemImage: "checkmark") } else { Text(s.title) }
                    }
                }
            }
            Menu("Fade Out") {
                ForEach(FadeShape.allCases) { s in
                    Button { edit { $0.fadeOutShape = s == .equalPower ? nil : s } } label: {
                        if clip.outShape == s { Label(s.title, systemImage: "checkmark") } else { Text(s.title) }
                    }
                }
            }
            if clip.stretchSource != nil { Button("Remove Time Stretch") { store.removeStretch(clip.id) } }
            Button("Remove Fades") { edit { $0.fadeIn = 0; $0.fadeOut = 0 } }
            Menu("Move to Track") {
                ForEach(store.project.tracks.filter { $0.id != track.id }) { t in
                    Button(t.name) {
                        store.mutate { p in
                            guard let l = p.locate(clip: clip.id), let d = p.trackIndex(t.id) else { return }
                            p.tracks[d].clips.append(p.tracks[l.track].clips.remove(at: l.clip))
                        }
                    }
                }
            }
            Button("Delete", role: .destructive) {
                store.selection = .clip(clip.id)
                store.deleteSelection()
            }
        }
    }

    private func fadeHandle(x: CGFloat) -> some View {
        RoundedRectangle(cornerRadius: 2, style: .continuous)
            .fill(Color.white)
            .frame(width: 8, height: 8)
            .shadow(color: .black.opacity(0.5), radius: 1.5)
            .offset(x: x - 4, y: 1)
            .allowsHitTesting(false)
    }

    private func edit(_ change: @escaping (inout Clip) -> Void) {
        store.mutate { p in if let l = p.locate(clip: clip.id) { change(&p.tracks[l.track].clips[l.clip]) } }
    }

    /// One gesture: what it does is decided by where the clip was grabbed. Selection happens on pointer-down.
    private var drag: some Gesture {
        // Measured in the timeline's own space: measuring inside the clip would shift as the clip moves and make it shake.
        DragGesture(minimumDistance: 0, coordinateSpace: .named("lanes"))
            .onChanged { g in
                if origin == nil {
                    origin = clip
                    moved = false
                    snapped = nil
                    store.selection = .clip(clip.id)
                    let x = g.startLocation.x - CGFloat(clip.start * pps), y = g.startLocation.y - laneTop() - 4
                    cut = NSEvent.modifierFlags.contains(.command) || store.tool == .scissors ? clip.start + Double(x) / pps : nil
                    switch store.tool {
                    case .pointer:
                        if let m = fadeHandle(at: x, y) { mode = m }
                        else if x < 7 { mode = .left }
                        else if x > width - 7 { mode = .right; stretching = NSEvent.modifierFlags.contains(.option) }
                        else { mode = .move }
                    case .gain: mode = .gain
                    case .fade: mode = x < width / 2 ? .fadeIn : .fadeOut
                    case .scissors, .mute, .solo, .marquee: mode = .tool
                    }
                }
                guard let o = origin else { return }
                if store.tool == .marquee {
                    // Over a clip the marquee still selects time on the track.
                    let limit = store.project.reach
                    store.marquee = Marquee(track: track.id, start: min(limit, max(0, Double(g.startLocation.x) / pps)),
                                            end: min(limit, max(0, Double(g.location.x) / pps)))
                    return
                }
                if mode == .tool { return }
                if !moved {
                    let far = mode == .gain ? abs(g.translation.height) : mode == .fadeIn || mode == .fadeOut ? max(abs(g.translation.width), abs(g.translation.height)) : abs(g.translation.width)
                    guard far > 2 else { return }
                    moved = true
                    store.beginGesture()
                }
                if mode == .gain {
                    // Up is louder: 1 dB for every 4 points.
                    let db = min(24, max(-48, o.gain - Double(g.translation.height) / 4))
                    store.live { p in
                        guard let l = p.locate(clip: clip.id) else { return }
                        p.tracks[l.track].clips[l.clip].gain = (db * 2).rounded() / 2
                    }
                    return
                }
                if store.tool == .fade {
                    // The fade ends (or begins) where the pointer is.
                    let at = Double(g.location.x) / pps
                    store.live { p in
                        guard let l = p.locate(clip: clip.id) else { return }
                        // Sideways sets the length; up and down bends the curve.
                        if mode == .fadeIn {
                            p.tracks[l.track].clips[l.clip].fadeIn = min(o.duration - o.fadeOut, max(0, at - o.start))
                            let s = o.inShape.bent(by: -g.translation.height)
                            p.tracks[l.track].clips[l.clip].fadeInShape = s == .equalPower ? nil : s
                        } else {
                            p.tracks[l.track].clips[l.clip].fadeOut = min(o.duration - o.fadeIn, max(0, o.end - at))
                            let s = o.outShape.bent(by: -g.translation.height)
                            p.tracks[l.track].clips[l.clip].fadeOutShape = s == .equalPower ? nil : s
                        }
                    }
                    return
                }
                let dt = Double(g.translation.width) / pps
                let source = o.take?.duration ?? o.duration
                // Read everything snapping needs before the edit starts; reading the session mid-edit is not allowed.
                let targets = snapTargets()
                let over = mode == .move ? lane(under: g.location.y) : nil
                store.live { p in
                    guard let l = p.locate(clip: clip.id) else { return }
                    var c = p.tracks[l.track].clips[l.clip]
                    switch mode {
                    case .move:
                        c.start = snap(max(0, o.start + dt), length: o.duration, targets)
                    case .left:
                        let lowest = o.loop ? 0 : max(0, o.start - o.offset)
                        let s = min(o.end - 0.05, max(lowest, snap(o.start + dt, length: 0, targets)))
                        let delta = s - o.start
                        c.start = s
                        c.duration = o.duration - delta
                        var off = o.offset + delta
                        if o.loop, source > 0 { off = off.truncatingRemainder(dividingBy: source); if off < 0 { off += source } }
                        c.offset = max(0, off)
                    case .right:
                        let e = snap(o.end + dt, length: 0, targets)
                        if stretching {
                            // Option held: the same sound over a new length. While dragging it is shown by changing
                            // the speed; on release it is made again at its own pitch.
                            let d = min(o.duration * 10, max(o.duration / 10, max(0.05, e - o.start)))
                            c.rate = o.speed * o.duration / d
                            c.duration = d
                        } else {
                            let longest = o.loop ? Double.infinity : source - o.offset
                            c.duration = min(longest, max(0.05, e - o.start))
                        }
                    case .fadeIn:
                        c.fadeIn = min(o.duration - o.fadeOut, max(0, o.fadeIn + dt))
                        // Dragging the handle up or down bends the curve.
                        let s = o.inShape.bent(by: -g.translation.height)
                        c.fadeInShape = s == .equalPower ? nil : s
                    case .fadeOut:
                        c.fadeOut = min(o.duration - o.fadeIn, max(0, o.fadeOut - dt))
                        let s = o.outShape.bent(by: -g.translation.height)
                        c.fadeOutShape = s == .equalPower ? nil : s
                    case .gain, .tool:
                        break
                    }
                    p.tracks[l.track].clips[l.clip] = c
                }
                store.dropTrack = mode == .move ? over : nil
            }
            .onEnded { _ in
                // ⌘-click without dragging cuts the clip right there.
                if let cut, !moved { store.splitClip(clip.id, at: cut) }
                cut = nil
                if !moved {
                    if store.tool == .mute { store.toggleClipMute(clip.id) }
                    if store.tool == .solo { store.toggleTrack(track.id, solo: true) }
                }
                if store.tool == .marquee, let m = store.marquee, abs(m.end - m.start) * pps < 3 { store.marquee = nil }
                // Dropped on another track: the clip moves there.
                if mode == .move, moved, let to = store.dropTrack, to != track.id {
                    store.live { p in
                        guard let l = p.locate(clip: clip.id), let d = p.trackIndex(to) else { return }
                        p.tracks[d].clips.append(p.tracks[l.track].clips.remove(at: l.clip))
                    }
                }
                if stretching, moved, let o = origin, let l = store.layoutClip(clip.id) {
                    store.stretchClip(clip.id, to: l.duration, from: o, undoable: false)
                }
                stretching = false
                // Moved or trimmed into a neighbour on its track: the overlap becomes a crossfade.
                if moved, mode == .move || mode == .left || mode == .right {
                    store.live { p in store.crossfadeOverlaps(of: clip.id, in: &p) }
                }
                store.dropTrack = nil
                origin = nil
            }
    }

    private func spans() -> [(id: UUID, top: CGFloat, bottom: CGFloat)] {
        var top: CGFloat = 0
        var out: [(id: UUID, top: CGFloat, bottom: CGFloat)] = []
        for row in store.project.rows {
            switch row {
            case .group: top += Metrics.group
            case .track(let t):
                out.append((t.id, top, top + store.rowHeight(t)))
                top += store.rowHeight(t) + (t.lane == nil ? 0 : Metrics.lane)
            }
        }
        return out
    }
    private func laneTop() -> CGFloat { spans().first { $0.id == track.id }?.top ?? 0 }

    /// The track whose lane is at height `y` in the timeline.
    private func lane(under y: CGFloat) -> UUID? {
        spans().first { y >= $0.top && y < $0.bottom }?.id ?? track.id
    }

    /// Snaps a time (the clip's start, or its end when `length` > 0 fits better) to scenes, the playhead and other clips.
    private func snapTargets() -> [Double] {
        var targets: [Double] = [0, store.player.time]
        for s in store.project.scenes { targets.append(s.start); targets.append(s.end) }
        for tr in store.project.tracks { for c in tr.clips where c.id != clip.id { targets.append(c.start); targets.append(c.end) } }
        return targets
    }

    private func snap(_ t: Double, length: Double, _ targets: [Double]) -> Double {
        // ⌘ held: move freely whatever the mode.
        if store.editMode == .slip || NSEvent.modifierFlags.contains(.command) { snapped = nil; return t }
        if store.editMode == .grid {
            let step = store.gridStep
            return (t / step).rounded() * step
        }
        let reach = 7 / pps
        var best: (delta: Double, target: Double)?
        for target in targets {
            for edge in length > 0 ? [0, length] : [0] {
                let d = target - (t + edge)
                if abs(d) < reach, abs(d) < abs(best?.delta ?? .infinity) { best = (d, target) }
            }
        }
        guard let best else {
            // Only let go of a snap once the clip is clearly away from it, so it cannot buzz on the edge.
            if let s = snapped, abs(s - t) > reach * 1.6, abs(s - (t + length)) > reach * 1.6 { snapped = nil }
            return t
        }
        if snapped != best.target { snapped = best.target; Haptics.snap() }
        return t + best.delta
    }
}

/// A clip's fades over its full height: shaded above each curve, with the curve drawn on top.
struct FadeCurves: View {
    let clip: Clip
    let pps: Double

    var body: some View {
        SlicedCanvas(start: CGFloat(clip.start * pps), width: CGFloat(clip.duration * pps)) { ctx, size, _ in
            let w = size.width, h = size.height
            let fin = min(w, CGFloat(clip.fadeIn * pps)), fout = min(w, CGFloat(clip.fadeOut * pps))
            if fin >= 4 {
                let curve = FadeCurves.curve(from: 0, to: fin, height: h) { x in clip.inShape.gain(Float(x / fin)) }
                var shade = curve
                shade.addLine(to: CGPoint(x: 0, y: 0))
                shade.closeSubpath()
                ctx.fill(shade, with: .color(.black.opacity(0.35)))
                ctx.stroke(curve, with: .color(.white.opacity(0.8)), lineWidth: 1)
            }
            if fout >= 4 {
                let curve = FadeCurves.curve(from: w - fout, to: w, height: h) { x in clip.outShape.gain(Float((w - x) / fout)) }
                var shade = curve
                shade.addLine(to: CGPoint(x: w, y: 0))
                shade.closeSubpath()
                ctx.fill(shade, with: .color(.black.opacity(0.35)))
                ctx.stroke(curve, with: .color(.white.opacity(0.8)), lineWidth: 1)
            }
        }
        .allowsHitTesting(false)
    }

    /// y = height · (1 − gain) from x0 to x1, one point per pixel.
    static func curve(from x0: CGFloat, to x1: CGFloat, height h: CGFloat, gain: (CGFloat) -> Float) -> Path {
        var path = Path()
        var x = x0
        path.move(to: CGPoint(x: x, y: h * CGFloat(1 - gain(x))))
        while x < x1 {
            x = min(x1, x + 1)
            path.addLine(to: CGPoint(x: x, y: h * CGFloat(1 - gain(x))))
        }
        return path
    }
}

/// Draws what will actually be heard: the source from its offset, looped if needed, scaled by gain and fades.
/// Only the part near the screen is drawn, and it is redrawn only when something it shows has changed.
struct WaveformView: View {
    @Environment(TimelineScroll.self) private var scroll
    let clip: Clip
    let url: URL?
    let color: Color
    let pps: Double

    var body: some View {
        let width = CGFloat(clip.duration * pps)
        if width <= 2048 {
            WaveCanvas(clip: clip, url: url, color: color, pps: pps, from: 0).equatable()
        } else if let w = scroll.window(start: CGFloat(clip.start * pps), width: width) {
            // Started on a whole half-point from the clip's start, the same grid the pinch drawing samples on.
            let lo = (w.lo * 2).rounded(.down) / 2
            WaveCanvas(clip: clip, url: url, color: color, pps: pps, from: lo).equatable()
                .frame(width: w.hi - lo)
                .offset(x: lo)
                .frame(maxWidth: .infinity, alignment: .leading)
        } else {
            Color.clear
        }
    }
}

struct WaveCanvas: View, Equatable {
    let clip: Clip
    let url: URL?
    let color: Color
    let pps: Double
    /// Where this canvas starts inside the clip, in points.
    let from: CGFloat
    /// The waveform detail in force when this was made, so a change of it redraws the waveform.
    var detail = AudioCache.peaksPerSecond
    var mode = WaveCanvas.colourMode

    static func == (a: WaveCanvas, b: WaveCanvas) -> Bool {
        let x = a.clip, y = b.clip
        return a.url == b.url && a.pps == b.pps && a.from == b.from && a.color == b.color && a.detail == b.detail && a.mode == b.mode
            && x.offset == y.offset && x.speed == y.speed && x.loop == y.loop && x.gain == y.gain && x.duration == y.duration
            && x.fadeIn == y.fadeIn && x.fadeOut == y.fadeOut && x.inShape == y.inShape && x.outShape == y.outShape
    }

    var body: some View {
        Canvas { ctx, size in
            var c = ctx
            Self.draw(&c, clip: clip, url: url, pps: pps, from: from, width: size.width, height: size.height, color: color)
        }
        .allowsHitTesting(false)
    }

    /// How waveforms are coloured: 0 the track's colour; 1 a colour map, pale, leaning teal where the sound is low and
    /// peach where it is bright; 2 multiband, the same reading in strong colour, blue for lows through green to amber.
    static var colourMode: Int { UserDefaults.standard.integer(forKey: "waveColour") }
    // Bright and clean, in FL Studio's order: warm orange where the sound is low and heavy, green through the middle,
    // teal to blue where it is bright.
    private static let strong: [(Float, SIMD3<Float>)] = [(0, SIMD3(1.00, 0.36, 0.14)), (0.28, SIMD3(0.98, 0.66, 0.16)), (0.52, SIMD3(0.36, 0.88, 0.34)),
                                                           (0.78, SIMD3(0.14, 0.82, 0.70)), (1, SIMD3(0.30, 0.58, 1.00))]
    private static let pale: [(Float, SIMD3<Float>)] = [(0, SIMD3(0.40, 0.68, 0.63)), (0.38, SIMD3(0.80, 0.89, 0.70)), (0.6, SIMD3(0.95, 0.94, 0.75)),
                                                         (1, SIMD3(0.93, 0.72, 0.52))]
    private static func shade(_ stops: [(Float, SIMD3<Float>)], _ t: Float) -> SIMD3<Float> {
        for i in 1..<stops.count where t <= stops[i].0 {
            let f = (t - stops[i - 1].0) / max(0.0001, stops[i].0 - stops[i - 1].0)
            return stops[i - 1].1 + (stops[i].1 - stops[i - 1].1) * f
        }
        return stops[stops.count - 1].1
    }

    /// The waveform as it really is, one column for every point across: the lowest and highest the sound reaches inside
    /// that column, with its sign kept, so the shape above the centre line and the shape below it are the sound's own
    /// and not mirror images. Zoomed out, each column covers many samples and is read from a measured summary. Zoomed
    /// in, each column is read straight from the samples it covers, so every stage between "the whole clip" and "single
    /// samples" shows exactly what is there. Past one sample a point, the value glides between neighbouring samples.
    /// Columns are half a point apart, so on a Retina screen there is one for every pixel.
    private static let step: CGFloat = 0.5

    private static func columns(clip: Clip, url: URL, pps: Double, from: CGFloat, width: CGFloat) -> (cols: [(lo: Float, hi: Float)], line: Bool, dx: CGFloat)? {
        guard let buf = AudioCache.shared.buffer(url), let ch = buf.floatChannelData else { return nil }
        let count = Int(buf.frameLength)
        guard count > 1 else { return nil }
        let fs = AudioCache.sampleRate
        let per = fs * max(0.01, clip.speed) / pps * Double(step)     // samples in one column
        let coarse = per > 400
        // One sample or fewer to a column: the wave is a single line, drawn through the sound's own values.
        // Up to three samples to a column the wave is still a single line, drawn through the sound's own values, with
        // enough points across that none is skipped. Past that it is a band, one column for every pixel.
        let line = per <= 3
        let dx = line ? step / CGFloat(max(1, per.rounded(.up))) : step
        let summary = coarse ? AudioCache.shared.extremes(url) : []
        let rate = AudioCache.peaksPerSecond
        if coarse, summary.count < 2 { return nil }
        let gain = Float(dbToLinear(clip.gain))
        let l = ch[0], r = ch[1]
        var out: [(lo: Float, hi: Float)] = []
        let n = Int(width / dx)
        out.reserveCapacity(n + 2)
        var x = 0
        while x <= n + 1 {
            let rel = Double(from + CGFloat(x) * dx) / pps
            let t0 = clip.offset + rel * clip.speed, t1 = t0 + clip.speed / pps * Double(dx)
            var lo: Float = 0, hi: Float = 0
            if coarse {
                var b0 = Int(t0 * rate)
                let b1 = max(b0 + 1, Int(t1 * rate))
                if !clip.loop, b0 >= summary.count { break }
                lo = .greatestFiniteMagnitude; hi = -.greatestFiniteMagnitude
                while b0 < b1 {
                    let j = clip.loop ? b0 % summary.count : min(summary.count - 1, b0)
                    lo = min(lo, summary[j].x); hi = max(hi, summary[j].y)
                    b0 += 1
                }
            } else if line {
                let exact = t0 * fs
                var i = Int(exact.rounded(.down))
                if !clip.loop, i >= count - 1 { if i >= count { break }; i = count - 2 }
                let f = Float(exact - exact.rounded(.down))
                let a = clip.loop ? ((i % count) + count) % count : max(0, i), b = clip.loop ? (a + 1) % count : min(count - 1, a + 1)
                let va = (l[a] + r[a]) * 0.5, vb = (l[b] + r[b]) * 0.5
                lo = va + (vb - va) * f; hi = lo
            } else {
                var i = Int(t0 * fs)
                let end = max(i + 1, Int(t1 * fs))
                if !clip.loop, i >= count { break }
                lo = .greatestFiniteMagnitude; hi = -.greatestFiniteMagnitude
                while i < end {
                    let j = clip.loop ? ((i % count) + count) % count : min(count - 1, max(0, i))
                    let v = (l[j] + r[j]) * 0.5
                    lo = min(lo, v); hi = max(hi, v)
                    i += 1
                }
            }
            var env: Float = 1
            if clip.fadeIn > 0, rel < clip.fadeIn { env *= clip.inShape.gain(Float(rel / clip.fadeIn)) }
            let left = clip.duration - rel
            if clip.fadeOut > 0, left < clip.fadeOut { env *= clip.outShape.gain(Float(max(0, left) / clip.fadeOut)) }
            // The sound's own level, untouched: a lift for quiet sound squares off every peak and the wave stops
            // looking like itself.
            let g = gain * env
            out.append((max(-1, min(1, lo * g)), max(-1, min(1, hi * g))))
            x += 1
        }
        guard out.count > 1 else { return nil }
        if !line {
            // Joined up: a column reaches at least to where its neighbour left off, so a fast swing is unbroken.
            for i in 1..<out.count {
                if out[i].lo > out[i - 1].hi { out[i].lo = out[i - 1].hi }
                if out[i].hi < out[i - 1].lo { out[i].hi = out[i - 1].lo }
            }
        }
        return (out, line, dx)
    }

    /// The line for columns `range`. Zoomed in, it runs through the sound's own values. Zoomed out, it is still one
    /// line, the way FL Studio draws it: in each column it runs from the lowest the sound reaches to the highest, then
    /// across to the next column and back down, so a dense stretch reads as fine soft hatching and not as a solid block
    /// with hard edges. It is always stroked with a smoothed pen.
    private static func shape(_ cols: [(lo: Float, hi: Float)], _ range: Range<Int>, line: Bool, dx: CGFloat, mid: CGFloat) -> Path {
        var path = Path()
        func y(_ v: Float) -> CGFloat { mid - CGFloat(v) * (mid - 1) }
        let last = min(cols.count - 1, range.upperBound)   // reaches to the next point, so neighbours meet
        guard last > range.lowerBound else { return path }
        if line {
            path.move(to: CGPoint(x: CGFloat(range.lowerBound) * dx, y: y(cols[range.lowerBound].hi)))
            for i in (range.lowerBound + 1)...last { path.addLine(to: CGPoint(x: CGFloat(i) * dx, y: y(cols[i].hi))) }
            return path
        }
        // A solid shape: along the tops, back along the bottoms, one point for every pixel, never thinner than one.
        func edge(_ i: Int) -> (CGFloat, CGFloat) {
            var top = y(cols[i].hi), bottom = y(cols[i].lo)
            if bottom - top < 1 { let m = (top + bottom) / 2; top = m - 0.5; bottom = m + 0.5 }
            return (top, bottom)
        }
        path.move(to: CGPoint(x: CGFloat(range.lowerBound) * dx, y: edge(range.lowerBound).0))
        for i in (range.lowerBound + 1)...last { path.addLine(to: CGPoint(x: CGFloat(i) * dx, y: edge(i).0)) }
        for i in stride(from: last, through: range.lowerBound, by: -1) { path.addLine(to: CGPoint(x: CGFloat(i) * dx, y: edge(i).1)) }
        path.closeSubpath()
        return path
    }

    /// The waveform's outline for `width` points of a clip starting `from` points in, in a box `height` tall.
    static func path(clip: Clip, url: URL?, pps: Double, from: CGFloat, width: CGFloat, height: CGFloat) -> Path {
        guard let url, let c = columns(clip: clip, url: url, pps: pps, from: from, width: width) else { return Path() }
        let p = shape(c.cols, 0..<c.cols.count, line: c.line, dx: c.dx, mid: height / 2)
        return c.line ? p.strokedPath(StrokeStyle(lineWidth: 1.2, lineCap: .round, lineJoin: .round)) : p
    }

    /// Draws the waveform for `width` points of a clip starting `from` points in, in the colouring chosen in Settings.
    static func draw(_ ctx: inout GraphicsContext, clip: Clip, url: URL?, pps: Double, from: CGFloat, width: CGFloat, height: CGFloat, color: Color) {
        guard let url, let c = columns(clip: clip, url: url, pps: pps, from: from, width: width) else { return }
        let mode = colourMode
        let mid = height / 2
        let pen = StrokeStyle(lineWidth: c.line ? 1.2 : 1, lineCap: .round, lineJoin: .round)
        func paint(_ path: Path, _ color: Color) {
            if c.line { ctx.stroke(path, with: .color(color), style: pen) } else { ctx.fill(path, with: .color(color)) }
        }
        if mode == 0 {
            paint(shape(c.cols, 0..<c.cols.count, line: c.line, dx: c.dx, mid: mid), color.opacity(0.95))
        } else {
            // One waveform, drawn once, its colour gliding along its length like FL Studio's: the colour is read every
            // few points from a long stretch of sound around that place (at least a third of a second, and at least a
            // hundred points across), and blended smoothly in between. Cut into separately coloured pieces it flickered
            // between neighbouring shades every few pixels, and that was the speckle.
            let bands = AudioCache.shared.bands(url)
            let rate = AudioCache.peaksPerSecond
            let stops = mode == 2 ? strong : pale
            let reach = max(0.35, 50 / pps) * clip.speed
            func tone(at x: CGFloat) -> Float {
                guard bands.count > 1 else { return 0.5 }
                let t = clip.offset + Double(from + x) / pps * clip.speed
                let j0 = Int((t - reach) * rate), j1 = Int((t + reach) * rate)
                let hop = max(1, (j1 - j0) / 24)
                var v = SIMD3<Float>(0, 0, 0)
                var j = j0
                while j <= j1 {
                    let k = clip.loop ? ((j % bands.count) + bands.count) % bands.count : min(bands.count - 1, max(0, j))
                    v += bands[k]
                    j += hop
                }
                // Highs carry far less level than lows for the same loudness to the ear, so they are weighed up; then
                // the middle of the range is spread out, since most sound lives there.
                let w = SIMD3<Float>(v.x, v.y * 1.8, v.z * 3.6)
                return min(1, max(0, ((w.y * 0.5 + w.z) / max(0.000001, w.x + w.y + w.z) - 0.18) / 0.62))
            }
            let span = max(1, CGFloat(c.cols.count - 1) * c.dx)
            let every: CGFloat = 12
            var raw: [Float] = []
            var x: CGFloat = 0
            while x <= span + every { raw.append(tone(at: x)); x += every }
            // Eased once more between neighbours, so no step between two readings shows.
            let soft = raw.indices.map { i in (raw[max(0, i - 1)] + raw[i] * 2 + raw[min(raw.count - 1, i + 1)]) / 4 }
            let gradient = Gradient(stops: soft.enumerated().map { i, v in
                let t = shade(stops, v)
                return Gradient.Stop(color: Color(red: Double(t.x), green: Double(t.y), blue: Double(t.z)), location: min(1, CGFloat(i) * every / (span + every)))
            })
            let path = shape(c.cols, 0..<c.cols.count, line: c.line, dx: c.dx, mid: mid)
            let shading = GraphicsContext.Shading.linearGradient(gradient, startPoint: .zero, endPoint: CGPoint(x: span + every, y: 0))
            if c.line { ctx.stroke(path, with: shading, style: pen) } else { ctx.fill(path, with: shading) }
        }
        // Zoomed in until samples stand apart: a dot on each one.
        let apart = CGFloat(pps / (AudioCache.sampleRate * max(0.01, clip.speed)))
        if apart >= 3, let buf = AudioCache.shared.buffer(url), let ch = buf.floatChannelData {
            let fs = AudioCache.sampleRate, count = Int(buf.frameLength)
            let gain = Float(dbToLinear(clip.gain))
            var dots = Path()
            var i = Int(((clip.offset + Double(from) / pps * clip.speed) * fs).rounded(.down))
            let last = Int(((clip.offset + Double(from + width) / pps * clip.speed) * fs).rounded(.up))
            while i <= last, count > 0 {
                defer { i += 1 }
                let j = clip.loop ? ((i % count) + count) % count : i
                guard j >= 0, j < count else { continue }
                let v = max(-1, min(1, (ch[0][j] + ch[1][j]) * 0.5 * gain))
                let t = (Double(i) / fs - clip.offset) / max(0.01, clip.speed)
                dots.addEllipse(in: CGRect(x: CGFloat(t * pps) - from - 1.5, y: mid - CGFloat(v) * (mid - 1) - 1.5, width: 3, height: 3))
            }
            ctx.fill(dots, with: .color(mode == 0 ? color : Color.white.opacity(0.9)))
        }
    }
}

// MARK: - Automation

struct AutomationLane: View {
    @Environment(Store.self) private var store
    let track: Track
    let param: AutoParam
    let pps: Double
    @State private var dragging: UUID?
    /// The point whose stretch to the next one is being bent.
    @State private var bending: UUID?

    private let pad: CGFloat = 8
    private func y(_ v: Double) -> CGFloat { pad + CGFloat(1 - param.unit(v)) * (Metrics.lane - 2 * pad) }
    private func value(_ y: CGFloat) -> Double { param.value(unit: 1 - Double((y - pad) / (Metrics.lane - 2 * pad))) }

    private var resting: Double {
        switch param {
        case .volume: 0
        case .highCut: track.highCut
        case .lowCut: track.lowCut
        case .send: track.send
        case .x: track.spatial ? track.position.x : track.pan
        case .y: track.position.y
        case .z: track.position.z
        }
    }

    var body: some View {
        let keys = track.keys(param)
        let color = track.kind.color
        ZStack(alignment: .topLeading) {
            Rectangle().fill(Color.black.opacity(0.1))
                .contentShape(Rectangle())
                .gesture(SpatialTapGesture(count: 2).onEnded { g in
                    let k = Keyframe(time: max(0, Double(g.location.x) / pps), value: value(g.location.y))
                    store.mutate { p in
                        guard let i = p.trackIndex(track.id) else { return }
                        var list = p.tracks[i].keys(param)
                        list.append(k)
                        p.tracks[i].automation[param.rawValue] = list.sorted { $0.time < $1.time }
                    }
                })
            SlicedCanvas(start: 0, width: CGFloat(store.project.reach * pps) + 24) { ctx, size, near in
                var path = Path()
                if keys.isEmpty {
                    path.move(to: CGPoint(x: 0, y: y(resting)))
                    path.addLine(to: CGPoint(x: size.width, y: y(resting)))
                    ctx.stroke(path, with: .color(color.opacity(0.4)), style: StrokeStyle(lineWidth: 1, dash: [4, 4]))
                } else {
                    // Sampled from the same function the engine uses, so holds and bent curves draw as they sound.
                    var x = max(0, near.lowerBound - 3)
                    let first = CGPoint(x: x, y: y(interpolate(keys, at: Double(x) / pps, log: param.isLog) ?? keys[0].value))
                    path.move(to: first)
                    var last = first
                    while x <= min(size.width, near.upperBound + 3) {
                        let v = interpolate(keys, at: Double(x) / pps, log: param.isLog) ?? keys[0].value
                        last = CGPoint(x: x, y: y(v))
                        path.addLine(to: last)
                        x += 1.5
                    }
                    // A faint wash from the line down to the floor of the lane, and one fine line: the shape reads at a
                    // glance without a slab of colour over the lane.
                    var under = path
                    under.addLine(to: CGPoint(x: last.x, y: size.height))
                    under.addLine(to: CGPoint(x: first.x, y: size.height))
                    under.closeSubpath()
                    ctx.fill(under, with: .color(color.opacity(0.07)))
                    ctx.stroke(path, with: .color(color.opacity(0.95)), style: StrokeStyle(lineWidth: 1, lineJoin: .round))
                }
            }
            .allowsHitTesting(false)
            // The middle of each stretch between two points is a small handle: drag it up or down to bend the stretch
            // into a curve, double-click it to make it straight again.
            ForEach(Array(zip(keys, keys.dropFirst())), id: \.0.id) { a, b in
                if a.curve != "hold", (b.time - a.time) * pps > 26 {
                    let mid = (a.time + b.time) / 2
                    let at = interpolate(keys, at: mid, log: param.isLog) ?? a.value
                    Circle()
                        .strokeBorder(color.opacity(bending == a.id ? 1 : 0.7), lineWidth: 1)
                        .background(Circle().fill(Color.black.opacity(0.5)))
                        .frame(width: 7, height: 7)
                        .frame(width: 18, height: 18)
                        .contentShape(Rectangle())
                        .position(x: CGFloat(mid * pps), y: y(at))
                        .gesture(DragGesture(minimumDistance: 1, coordinateSpace: .named("lane-\(track.id)-\(param.rawValue)"))
                            .onChanged { g in
                                if bending == nil { bending = a.id; store.beginGesture() }
                                // Where the pointer is between the two values, as the bend that puts the curve's middle there.
                                let ya = y(a.value), yb = y(b.value)
                                guard abs(yb - ya) > 2 else { return }
                                let m = min(0.97, max(0.03, Double((g.location.y - ya) / (yb - ya))))
                                // The curve's middle sits at 0.5^(1/(1-bend)) of the way; turned round, that gives the bend.
                                let value = min(0.97, max(-0.97, m < 0.5 ? 1 - log(0.5) / log(m) : -(1 - log(0.5) / log(1 - m))))
                                store.live { p in
                                    guard let i = p.trackIndex(track.id) else { return }
                                    var list = p.tracks[i].keys(param)
                                    if let j = list.firstIndex(where: { $0.id == a.id }) { list[j].curve = nil; list[j].bend = abs(value) < 0.03 ? nil : value }
                                    p.tracks[i].automation[param.rawValue] = list
                                }
                            }
                            .onEnded { _ in bending = nil })
                        .simultaneousGesture(TapGesture(count: 2).onEnded {
                            store.mutate { p in
                                guard let i = p.trackIndex(track.id) else { return }
                                var list = p.tracks[i].keys(param)
                                if let j = list.firstIndex(where: { $0.id == a.id }) { list[j].bend = nil }
                                p.tracks[i].automation[param.rawValue] = list
                            }
                        })
                        .hint("Drag up or down to bend this stretch into a curve. Double-click to straighten it.")
                }
            }
            if keys.isEmpty {
                Text("Double-click to add a point")
                    .font(.system(size: 10.5))
                    .foregroundStyle(Theme.tertiary)
                    .padding(.leading, 10)
                    .padding(.top, 6)
                    .allowsHitTesting(false)
            }
            ForEach(keys) { k in
                Circle()
                    .fill(dragging == k.id ? Color.white : color)
                    .frame(width: 7, height: 7)
                    .scaleEffect(dragging == k.id ? 1.3 : 1)
                    .frame(width: 22, height: 22)
                    .contentShape(Rectangle())
                    .position(x: CGFloat(k.time * pps), y: y(k.value))
                    .gesture(DragGesture(minimumDistance: 0, coordinateSpace: .named("lane-\(track.id)-\(param.rawValue)"))
                        .onChanged { g in
                            if dragging == nil { dragging = k.id; store.beginGesture() }
                            store.live { p in
                                guard let i = p.trackIndex(track.id) else { return }
                                var list = p.tracks[i].keys(param)
                                guard let j = list.firstIndex(where: { $0.id == k.id }) else { return }
                                list[j].time = min(p.duration, max(0, Double(g.location.x) / pps))
                                list[j].value = value(g.location.y)
                                p.tracks[i].automation[param.rawValue] = list.sorted { $0.time < $1.time }
                            }
                        }
                        .onEnded { _ in dragging = nil })
                    .contextMenu {
                        ForEach([("Straight line to next", nil as String?), ("Hold, then jump", "hold"), ("Ease in and out", "smooth")], id: \.0) { item in
                            Button(item.0) {
                                store.mutate { p in
                                    guard let i = p.trackIndex(track.id) else { return }
                                    var list = p.tracks[i].keys(param)
                                    if let j = list.firstIndex(where: { $0.id == k.id }) { list[j].curve = item.1; list[j].bend = nil }
                                    p.tracks[i].automation[param.rawValue] = list
                                }
                            }
                        }
                        Divider()
                        Button("Delete Point", role: .destructive) {
                            store.mutate { p in
                                guard let i = p.trackIndex(track.id) else { return }
                                let list = p.tracks[i].keys(param).filter { $0.id != k.id }
                                p.tracks[i].automation[param.rawValue] = list.isEmpty ? nil : list
                            }
                        }
                    }
                    .hint(param.format(k.value))
            }
        }
        .frame(height: Metrics.lane)
        .coordinateSpace(name: "lane-\(track.id)-\(param.rawValue)")
        .overlay(alignment: .bottom) { Rectangle().fill(Theme.line).frame(height: 1) }
    }
}


/// A sound file dragged over a lane, from the library or from Finder. Follows the pointer so the lane can show where it will land.
struct LaneDrop: DropDelegate {
    let store: Store
    let track: UUID
    let pps: Double
    @Binding var at: Double?

    /// The start time under the pointer. Within 7 pt of the playhead it lands exactly on it.
    private func time(_ info: DropInfo) -> Double {
        let t = max(0, Double(info.location.x) / pps)
        return abs(t - store.player.time) * pps < 7 ? store.player.time : t
    }
    func validateDrop(info: DropInfo) -> Bool { info.hasItemsConforming(to: [.fileURL]) }
    func dropEntered(info: DropInfo) { at = time(info) }
    func dropUpdated(info: DropInfo) -> DropProposal? {
        let t = time(info)
        if t != at { at = t }
        return DropProposal(operation: .copy)
    }
    func dropExited(info: DropInfo) { at = nil }
    func performDrop(info: DropInfo) -> Bool {
        let start = time(info)
        at = nil
        store.library.dragged = nil
        let providers = info.itemProviders(for: [.fileURL])
        guard !providers.isEmpty else { return false }
        Task { @MainActor in
            var t = start
            for p in providers {
                let url: URL? = await withCheckedContinuation { done in
                    _ = p.loadObject(ofClass: URL.self) { u, _ in done.resume(returning: u) }
                }
                guard let url, ["wav", "mp3", "m4a", "aif", "aiff", "caf", "flac"].contains(url.pathExtension.lowercased()),
                      let id = store.importAudio(url, track: track, at: t), let l = store.project.locate(clip: id) else { continue }
                t += store.project.tracks[l.track].clips[l.clip].duration
                store.selection = .clip(id)
            }
        }
        return true
    }
}
