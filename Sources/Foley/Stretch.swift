import AVFoundation

// mitroley. Copyright © 2026 Ayan Mitra. All rights reserved.

/// Time stretch: a sound made longer or shorter with its pitch left as it was. (Speed, in the clip's panel, changes
/// both together, like tape.) The stretched sound is written as a new take, so the original is one click away.
enum TimeStretch {
    /// Writes `source` stretched to `factor` times its length (2 = twice as long) into `out`. Returns the new length.
    static func render(_ source: URL, factor: Double, to out: URL) throws -> Double {
        let file = try AVAudioFile(forReading: source)
        let format = file.processingFormat
        let engine = AVAudioEngine()
        let player = AVAudioPlayerNode()
        let pitch = AVAudioUnitTimePitch()
        pitch.rate = Float(min(32, max(1.0 / 32, 1 / factor)))
        pitch.pitch = 0
        pitch.overlap = 16
        engine.attach(player)
        engine.attach(pitch)
        engine.connect(player, to: pitch, format: format)
        engine.connect(pitch, to: engine.mainMixerNode, format: format)
        try engine.enableManualRenderingMode(.offline, format: format, maximumFrameCount: 4096)
        try engine.start()
        player.scheduleFile(file, at: nil)
        player.play()
        let total = AVAudioFramePosition((Double(file.length) * factor).rounded())
        let settings: [String: Any] = [AVFormatIDKey: kAudioFormatLinearPCM, AVSampleRateKey: format.sampleRate, AVNumberOfChannelsKey: format.channelCount,
                                       AVLinearPCMBitDepthKey: 24, AVLinearPCMIsFloatKey: false, AVLinearPCMIsBigEndianKey: false]
        let writer = try AVAudioFile(forWriting: out, settings: settings, commonFormat: format.commonFormat, interleaved: format.isInterleaved)
        guard let buffer = AVAudioPCMBuffer(pcmFormat: engine.manualRenderingFormat, frameCapacity: engine.manualRenderingMaximumFrameCount) else {
            throw ServiceError(message: "Could not make room to stretch the sound.")
        }
        var written: AVAudioFramePosition = 0
        while written < total {
            let want = AVAudioFrameCount(min(AVAudioFramePosition(buffer.frameCapacity), total - written))
            let status = try engine.renderOffline(want, to: buffer)
            guard status == .success, buffer.frameLength > 0 else { break }
            try writer.write(from: buffer)
            written += AVAudioFramePosition(buffer.frameLength)
        }
        player.stop()
        engine.stop()
        guard written > 0 else { throw ServiceError(message: "The sound could not be stretched.") }
        return Double(written) / format.sampleRate
    }
}

extension Clip {
    /// The take this clip's stretched take was made from, and how many times longer the stretch made it. nil when the
    /// take playing is not a stretched one. A stretch is always added straight after the take it was made from.
    var stretchSource: (take: Int, factor: Double)? {
        guard takes.indices.contains(activeTake), takes[activeTake].file.contains("/stretch-") else { return nil }
        let t = takes[activeTake]
        // Recorded with the stretch when it was made.
        if let file = t.stretchOf, let by = t.stretchBy, by > 0, let i = takes.firstIndex(where: { $0.file == file }) { return (i, by) }
        // A stretch made before that was recorded: the take whose length, at some sensible factor, is the nearest
        // earlier one. With one other take there is no doubt.
        let others = takes.indices.filter { $0 != activeTake && !takes[$0].file.contains("/stretch-") && takes[$0].duration > 0 }
        guard let i = others.count == 1 ? others.first : others.last(where: { $0 < activeTake }), t.duration > 0 else { return nil }
        return (i, t.duration / takes[i].duration)
    }
}

extension Store {
    /// Puts a stretched clip back to the sound and length it had before. The stretched take is kept in the list.
    func removeStretch(_ id: UUID) {
        guard let l = project.locate(clip: id), let s = project.tracks[l.track].clips[l.clip].stretchSource else {
            say("That clip is not time stretched.")
            return
        }
        mutate { p in
            guard let l = p.locate(clip: id) else { return }
            var c = p.tracks[l.track].clips[l.clip]
            let source = c.takes[s.take].duration
            c.activeTake = s.take
            c.offset = min(max(0, source - 0.05), c.offset / s.factor)
            let length = c.duration / s.factor
            c.fadeIn = c.fadeIn / s.factor
            c.fadeOut = c.fadeOut / s.factor
            c.duration = c.loop ? length : min(length, max(0.05, source - c.offset))
            c.fadeIn = min(c.fadeIn, c.duration); c.fadeOut = min(c.fadeOut, max(0, c.duration - c.fadeIn))
            p.tracks[l.track].clips[l.clip] = c
        }
        say("Time stretch removed. The clip is back to its own length and sound.")
    }
    /// Stretches a clip so that what it plays now lasts `length` seconds, at the same pitch. `from` is the clip as it
    /// was before a drag changed it (nil: as it is now). One undo puts everything back.
    func stretchClip(_ id: UUID, to length: Double, from before: Clip? = nil, undoable: Bool = true) {
        guard let l = project.locate(clip: id) else { return }
        let o = before ?? project.tracks[l.track].clips[l.clip]
        guard let take = o.take else { say("That clip has no sound yet."); return }
        // What is heard now runs o.duration seconds and uses o.duration × speed seconds of the source.
        let factor = length / max(0.01, o.duration * o.speed)
        guard length >= 0.05, factor > 0.1, factor < 10 else { say("That is too far to stretch in one go. Stay between a tenth and ten times the length."); return }
        let name = "stretch-" + UUID().uuidString.prefix(8) + ".wav"
        let out = subfolder("Audio").appendingPathComponent(name)
        let source = url(for: take)
        busy = "Stretching \(o.name)"
        Task {
            defer { busy = nil }
            do {
                let made = try await Task.detached { try TimeStretch.render(source, factor: factor, to: out) }.value
                let change: (inout Project) -> Void = { p in
                    guard let l = p.locate(clip: id) else { return }
                    var c = o
                    var stretched = Take(file: "Audio/" + name, duration: made)
                    stretched.stretchOf = take.file
                    stretched.stretchBy = factor
                    c.takes.append(stretched)
                    c.activeTake = c.takes.count - 1
                    c.rate = nil
                    c.offset = o.offset * factor
                    c.duration = min(length, max(0.05, made - c.offset))
                    c.fadeIn = min(c.duration, o.fadeIn * length / max(0.01, o.duration))
                    c.fadeOut = min(max(0, c.duration - c.fadeIn), o.fadeOut * length / max(0.01, o.duration))
                    p.tracks[l.track].clips[l.clip] = c
                }
                if undoable { mutate(change) } else { live(change) }
                say(String(format: "%@ is now %.0f%% of its length, at the same pitch. The sound as it was is the take before it.", o.name, factor * o.speed * 100))
            } catch {
                say("Could not stretch that: \(error.localizedDescription)", error: true)
            }
        }
    }
}
