// Optional macOS headless trackpad smooth-scroll helper for sdl-kitty and pixcell.
//
// Terminal SGR-1006/1016 mouse protocols report only discrete wheel ticks (64/65).
// This background AppKit monitor emits line-oriented fractional trackpad scroll
// deltas, momentum phase, and screen coordinates to stdout:
//   scale <backingScaleFactor>
//   s <deltaY> <deltaX> <precise:0|1> <phaseRaw> <momentumRaw> <cursorX> <cursorY>
//
// Build: swiftc -O tools/sdlk-scroll-helper.swift -o build/sdlk-scroll-helper
import AppKit

let app = NSApplication.shared
app.setActivationPolicy(.prohibited)

let lock = NSLock()
func emit(_ line: String) {
    lock.lock()
    print(line)
    fflush(stdout)
    lock.unlock()
}

let scale = NSScreen.main?.backingScaleFactor ?? 2.0
emit("scale \(scale)")

NSEvent.addGlobalMonitorForEvents(matching: .scrollWheel) { event in
    let precise = event.hasPreciseScrollingDeltas ? 1 : 0
    let pt = CGEvent(source: nil)?.location ?? .zero
    emit(
        "s \(event.scrollingDeltaY) \(event.scrollingDeltaX) \(precise) "
            + "\(event.phase.rawValue) \(event.momentumPhase.rawValue) \(pt.x) \(pt.y)"
    )
}

// Exit cleanly when parent closes stdin pipe.
DispatchQueue.global(qos: .utility).async {
    var buf = [UInt8](repeating: 0, count: 64)
    while read(STDIN_FILENO, &buf, buf.count) > 0 {}
    DispatchQueue.main.async {
        NSApplication.shared.terminate(nil)
    }
}

app.run()
