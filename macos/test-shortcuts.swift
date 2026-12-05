import Carbon
import Cocoa

// Minimal stub so Shortcuts.swift compiles standalone without IMK or libchewing.
enum Settings {
    static func value(_ key: String) -> String? { nil }
    static func isOn(_ key: String) -> Bool { false }
}

@main
enum ShortcutsTests {
    private static var failures = 0

    private static func check(_ condition: Bool, _ name: String, line: Int = #line) {
        if condition {
            print("PASS \(name)")
        } else {
            print("FAIL \(name) (line \(line))")
            failures += 1
        }
    }

    static func main() {
        let rShiftDown = NSEvent.ModifierFlags(
            rawValue: NSEvent.ModifierFlags.shift.rawValue | UInt(NX_DEVICERSHIFTKEYMASK))
        let lShiftDown = NSEvent.ModifierFlags(
            rawValue: NSEvent.ModifierFlags.shift.rawValue | UInt(NX_DEVICELSHIFTKEYMASK))
        let bothShiftDown = NSEvent.ModifierFlags(
            rawValue: NSEvent.ModifierFlags.shift.rawValue
                | UInt(NX_DEVICELSHIFTKEYMASK | NX_DEVICERSHIFTKEYMASK))
        let cmdShiftDown = NSEvent.ModifierFlags(
            rawValue: NSEvent.ModifierFlags.shift.rawValue
                | NSEvent.ModifierFlags.command.rawValue
                | UInt(NX_DEVICERSHIFTKEYMASK | NX_DEVICELCMDKEYMASK))
        let none = NSEvent.ModifierFlags([])

        // 1. Device-dependent modifier detection & synthetic fallback.
        check(Shortcut.isModifierDown(keyCode: 60, flags: rShiftDown), "right shift down with device mask")
        check(!Shortcut.isModifierDown(keyCode: 60, flags: lShiftDown), "right shift up while left shift held")
        check(Shortcut.isModifierDown(keyCode: 60, flags: bothShiftDown), "right shift down while both shifts held")
        check(Shortcut.isModifierDown(keyCode: 56, flags: lShiftDown), "left shift down with device mask")
        check(!Shortcut.isModifierDown(keyCode: 56, flags: rShiftDown), "left shift up while right shift held")
        check(Shortcut.isModifierDown(keyCode: 60, flags: .shift), "synthetic shift without device bits falls back to true")
        check(!Shortcut.isModifierDown(keyCode: 60, flags: none), "empty flags is not down")

        // 2. Normal double tap within 0.4s window (including 0.35s gap > old 0.3s).
        do {
            var tap = ModifierDoubleTap()
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 1.00), "normal down1")
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 1.08), "normal up1")
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 1.43), "normal down2 (0.35s gap)")
            check(tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 1.50), "normal up2 fires")
        }

        // 3. Duplicate release must NOT wipe first tap.
        do {
            var tap = ModifierDoubleTap()
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 2.00)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 2.06)
            // Duplicate up1 event from macOS IMK.
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 2.061), "duplicate up1 ignored")
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 2.20)
            check(tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 2.26), "fires after duplicate up1")
        }

        // 4. Stray flagsChanged (keyCode == 0, unchanged flags) between taps must NOT wipe first tap.
        do {
            var tap = ModifierDoubleTap()
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 3.00)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 3.05)
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 0, flags: none, timestamp: 3.10), "stray keyCode 0 ignored")
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 3.20)
            check(tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 3.26), "fires after stray keyCode 0")
        }

        // 5. Dropped up1 recovers cleanly on the next tap.
        do {
            var tap = ModifierDoubleTap()
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 4.00)
            // up1 dropped! User taps again at 4.30..4.36, then once more at 4.50..4.56.
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 4.30), "down2 after dropped up1 refreshes")
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 4.36), "up2 registers as tap 1")
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 4.50)
            check(tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 4.56), "up3 fires cleanly")
        }

        // 6. Right Shift used as a modifier (Shift+A) must NOT count as a tap.
        do {
            var tap = ModifierDoubleTap()
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 5.00)
            tap.onKeyDown()
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 5.08), "Shift+A release not a tap")
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 5.15)
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 5.20), "next tap is only tap 1")
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 5.30)
            check(tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 5.36), "following double tap fires")
        }

        // 7. Another real modifier in between cancels pending first tap.
        do {
            var tap = ModifierDoubleTap()
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 6.00)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 6.05)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 55, flags: .command, timestamp: 6.10)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 55, flags: none, timestamp: 6.15)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 6.20)
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 6.25), "other modifier cancels first tap")
        }

        // 8. Cmd+RightShift chord is not a lone tap.
        do {
            var tap = ModifierDoubleTap()
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: cmdShiftDown, timestamp: 7.00)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: .command, timestamp: 7.05)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 55, flags: none, timestamp: 7.08)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 7.15)
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 7.20), "chorded shift not counted as tap 1")
        }

        // 9. Long hold > 0.4s and reset clear pending state.
        do {
            var tap = ModifierDoubleTap()
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 8.00)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 8.50) // 0.5s hold
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 8.60)
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 8.65), "long hold does not seed double tap")

            tap.reset()
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 9.00)
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 9.05)
            tap.reset()
            _ = tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: rShiftDown, timestamp: 9.15)
            check(!tap.onFlagsChanged(watchedKeyCode: 60, eventKeyCode: 60, flags: none, timestamp: 9.20), "reset clears pending first tap")
        }

        if failures > 0 {
            print("SHORTCUTS TESTS FAILED (\(failures))")
            exit(1)
        }
        print("SHORTCUTS TESTS OK")
    }
}
