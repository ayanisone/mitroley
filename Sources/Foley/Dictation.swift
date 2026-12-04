import AVFoundation
import Speech
import Observation
import AppKit

// mitroley. Copyright © 2026 Ayan Mitra.

/// Speech to text for the Claude panel, using the Mac's own speech recogniser. Words appear as they are spoken.
@MainActor @Observable
final class Dictation {
    var listening = false
    var problem: String?

    @ObservationIgnored private let engine = AVAudioEngine()
    @ObservationIgnored private var request: SFSpeechAudioBufferRecognitionRequest?
    @ObservationIgnored private var task: SFSpeechRecognitionTask?
    @ObservationIgnored private var recognizer = SFSpeechRecognizer()

    /// Starts or stops listening. `update` gets the whole text so far: what was already typed, then what was heard.
    func toggle(typed: String, update: @escaping (String) -> Void) {
        if listening { stop(); return }
        problem = nil
        SFSpeechRecognizer.requestAuthorization { status in
            AVCaptureDevice.requestAccess(for: .audio) { mic in
                Task { @MainActor in
                    guard status == .authorized else {
                        self.problem = "Speech recognition is off for mitroley. Turn it on in System Settings › Privacy & Security › Speech Recognition."
                        return
                    }
                    guard mic else {
                        self.problem = "The microphone is off for mitroley. Turn it on in System Settings › Privacy & Security › Microphone."
                        return
                    }
                    self.start(typed: typed, update: update)
                }
            }
        }
    }

    /// Everything settled so far: what was typed, then every stretch of speech already finished.
    @ObservationIgnored private var lead = ""
    /// The stretch being heard now, as last reported.
    @ObservationIgnored private var heard = ""
    @ObservationIgnored private var update: ((String) -> Void)?

    private func start(typed: String, update: @escaping (String) -> Void) {
        guard let recognizer, recognizer.isAvailable else {
            problem = "Speech recognition is not available for this Mac's language right now."
            return
        }
        let input = engine.inputNode
        let format = input.outputFormat(forBus: 0)
        guard format.sampleRate > 0, format.channelCount > 0 else {
            problem = "No microphone was found."
            return
        }
        input.removeTap(onBus: 0)
        // The microphone feeds whichever request is current, so a new one can take over without a gap.
        input.installTap(onBus: 0, bufferSize: 1024, format: format) { [weak self] buffer, _ in self?.feed(buffer) }
        do {
            engine.prepare()
            try engine.start()
        } catch {
            input.removeTap(onBus: 0)
            problem = "Could not start the microphone: \(error.localizedDescription)"
            return
        }
        lead = typed
        heard = ""
        self.update = update
        listening = true
        listen()
    }

    @ObservationIgnored private let gate = NSLock()
    @ObservationIgnored nonisolated(unsafe) private var current: SFSpeechAudioBufferRecognitionRequest?
    nonisolated private func feed(_ buffer: AVAudioPCMBuffer) {
        gate.lock(); let r = current; gate.unlock()
        r?.append(buffer)
    }

    /// `a` and `b` joined with one space between them where one is needed.
    private func joined(_ a: String, _ b: String) -> String {
        if a.isEmpty || b.isEmpty || a.hasSuffix(" ") || a.hasSuffix("\n") { return a + b }
        return a + " " + b
    }

    /// Keeps what has been heard in this stretch and starts the next one after it.
    private func settle() {
        if !heard.isEmpty { lead = joined(lead, heard); heard = "" }
    }

    /// Listens for one stretch of speech. The recogniser ends a stretch after a second or two of silence; listening
    /// then carries on with a new stretch, and what was already said stays. It used to stop there, or start the text
    /// again from nothing.
    private func listen() {
        guard listening, let recognizer else { return }
        let request = SFSpeechAudioBufferRecognitionRequest()
        request.shouldReportPartialResults = true
        // On this Mac when it can be, so what is said does not leave it.
        if recognizer.supportsOnDeviceRecognition { request.requiresOnDeviceRecognition = true }
        self.request = request
        gate.lock(); current = request; gate.unlock()
        task = recognizer.recognitionTask(with: request) { [weak self] result, error in
            let text = result?.bestTranscription.formattedString
            let done = result?.isFinal == true || error != nil
            Task { @MainActor in
                guard let self, self.request === request, self.listening else { return }
                if let text, !text.isEmpty {
                    // After a pause the recogniser can begin its text again from the first new word. Much shorter than
                    // what it had, and not the same beginning: that is a new stretch, so the old one is kept.
                    let old = self.heard
                    if old.count > 12, text.count < old.count / 2, !old.lowercased().hasPrefix(text.lowercased().prefix(8)) { self.settle() }
                    self.heard = text
                    self.update?(self.joined(self.lead, text))
                }
                if done {
                    self.settle()
                    self.task = nil
                    self.listen()
                }
            }
        }
    }

    func stop() {
        guard listening || request != nil else { return }
        listening = false
        engine.inputNode.removeTap(onBus: 0)
        engine.stop()
        gate.lock(); current = nil; gate.unlock()
        request?.endAudio()
        request = nil
        task?.finish()
        task = nil
        update = nil
    }
}

/// Double-clicking the bar at the top of a window does what the Mac is set to do there (zoom by default), as in other apps.
enum TitleBarDoubleClick {
    private static var installed = false

    static func install() {
        guard !installed else { return }
        installed = true
        NSEvent.addLocalMonitorForEvents(matching: .leftMouseDown) { event in
            guard event.clickCount == 2, let w = event.window, w.styleMask.contains(.titled), !(w is NSPanel),
                  w.attachedSheet == nil else { return event }
            // Only the strip above the content, and not on a button in it.
            guard event.locationInWindow.y > w.contentLayoutRect.maxY else { return event }
            if let frame = w.contentView?.superview, let hit = frame.hitTest(frame.convert(event.locationInWindow, from: nil)) {
                var v: NSView? = hit
                while let view = v {
                    if view is NSControl { return event }
                    v = view.superview
                }
            }
            switch UserDefaults.standard.string(forKey: "AppleActionOnDoubleClick") {
            case "Minimize": w.miniaturize(nil)
            case "None": break
            default: w.zoom(nil)
            }
            return nil
        }
    }
}
