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

        let rOpt = Shortcut(keyCode: 61, modifiers: 0, isModifierOnly: true)
        let rCmd = Shortcut(keyCode: 54, modifiers: 0, isModifierOnly: true)
        let combo = Shortcut(keyCode: 49, modifiers: NSEvent.ModifierFlags([.control, .option]).rawValue,
                             isModifierOnly: false)
        let rOptDown = NSEvent.ModifierFlags(
            rawValue: NSEvent.ModifierFlags.option.rawValue | UInt(NX_DEVICERALTKEYMASK))
        let rCmdDown = NSEvent.ModifierFlags(
            rawValue: NSEvent.ModifierFlags.command.rawValue | UInt(NX_DEVICERCMDKEYMASK))
        let cmdOptDown = NSEvent.ModifierFlags(
            rawValue: NSEvent.ModifierFlags.option.rawValue
                | NSEvent.ModifierFlags.command.rawValue
                | UInt(NX_DEVICERALTKEYMASK | NX_DEVICELCMDKEYMASK))
        let ctrlOptDown = NSEvent.ModifierFlags([.control, .option])

        // 10. Hold-to-talk (lone modifier >= 0.25s).
        do {
            var v = VoiceShortcutTracker()
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                           isARepeat: false, timestamp: 10.00, voice: rOpt, translate: rCmd) == .start(.voice),
                  "hold-to-talk starts on modifier down")
            check(v.phase == .recording, "phase is recording")
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: none,
                           isARepeat: false, timestamp: 10.50, voice: rOpt, translate: rCmd) == .stop,
                  "hold-to-talk stops on release >= 0.25s")
            check(v.phase == .transcribing, "phase is transcribing")
            v.finishFromDaemon()
            check(v.phase == .idle, "daemon finish returns to idle")
        }

        // 11. Short tap (< 0.25s) cancels cleanly, and tapping while transcribing cancels.
        do {
            var v = VoiceShortcutTracker()
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                           isARepeat: false, timestamp: 20.00, voice: rOpt, translate: rCmd) == .start(.voice),
                  "short tap starts on down")
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: none,
                           isARepeat: false, timestamp: 20.10, voice: rOpt, translate: rCmd) == .cancel,
                  "short tap < 0.25s cancels immediately")
            check(v.phase == .idle, "phase returns to idle after short tap")
            // Hold to transcribe, then tap again while transcribing -> cancels immediately.
            _ = v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                         isARepeat: false, timestamp: 22.00, voice: rOpt, translate: rCmd)
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: none,
                           isARepeat: false, timestamp: 23.00, voice: rOpt, translate: rCmd) == .stop,
                  "hold release enters transcribing")
            check(v.phase == .transcribing, "phase is transcribing")
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                           isARepeat: false, timestamp: 23.50, voice: rOpt, translate: rCmd) == .cancel,
                  "tap while transcribing cancels immediately")
            check(v.phase == .idle, "phase is idle after cancel")
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: none,
                           isARepeat: false, timestamp: 23.58, voice: rOpt, translate: rCmd) == .consume,
                  "release of cancel tap is consumed")
            // Can immediately start a new round afterwards.
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                           isARepeat: false, timestamp: 24.00, voice: rOpt, translate: rCmd) == .start(.voice),
                  "can start again cleanly after cancel")
        }

        // 12. Stuck .recording after dropped release: second press cancels cleanly.
        do {
            var v = VoiceShortcutTracker()
            _ = v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                         isARepeat: false, timestamp: 30.00, voice: rOpt, translate: rCmd)
            // Duplicate down within 150ms (Chromium/WebKit quirk) is ignored.
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                           isARepeat: false, timestamp: 30.02, voice: rOpt, translate: rCmd) == .consume,
                  "duplicate initial modifier down is ignored")
            check(v.phase == .recording, "stays recording on duplicate down")
            // Release dropped (e.g. Hex CGEventTap), user taps key again at 31.0s.
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                           isARepeat: false, timestamp: 31.00, voice: rOpt, translate: rCmd) == .cancel,
                  "second press after dropped release cancels stuck recording")
            check(v.phase == .idle, "phase returns to idle")
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: none,
                           isARepeat: false, timestamp: 31.08, voice: rOpt, translate: rCmd) == .consume,
                  "release after recovery cancel is consumed")
        }

        // 13. Chords with lone modifier never trigger or stay recording.
        do {
            var v = VoiceShortcutTracker()
            check(v.handle(eventType: .flagsChanged, keyCode: 61, flags: cmdOptDown,
                           isARepeat: false, timestamp: 50.00, voice: rOpt, translate: rCmd) == nil,
                  "Cmd+RightOption does not start voice")
            check(v.phase == .idle, "stays idle")
            // Right Option pressed first, then Cmd pressed before release -> cancels.
            _ = v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                         isARepeat: false, timestamp: 51.00, voice: rOpt, translate: rCmd)
            check(v.handle(eventType: .flagsChanged, keyCode: 55, flags: cmdOptDown,
                           isARepeat: false, timestamp: 51.05, voice: rOpt, translate: rCmd) == .cancel,
                  "adding another modifier while holding cancels voice")
            check(v.phase == .idle, "idle after chord cancel")
        }

        // 14. Combo shortcut: short tap cancels, hold transcribes, press while transcribing or stuck cancels.
        do {
            var v = VoiceShortcutTracker()
            check(v.handle(eventType: .keyDown, keyCode: 49, flags: ctrlOptDown,
                           isARepeat: false, timestamp: 60.00, voice: combo, translate: nil) == .start(.voice),
                  "combo starts on keyDown")
            check(v.handle(eventType: .keyDown, keyCode: 49, flags: ctrlOptDown,
                           isARepeat: true, timestamp: 60.05, voice: combo, translate: nil) == .consume,
                  "combo auto-repeat is consumed")
            check(v.handle(eventType: .keyUp, keyCode: 49, flags: ctrlOptDown,
                           isARepeat: false, timestamp: 60.12, voice: combo, translate: nil) == .cancel,
                  "combo short tap < 0.25s cancels")
            check(v.phase == .idle, "combo idle after short tap")
            // Hold >= 0.25s -> transcribing -> press again cancels.
            _ = v.handle(eventType: .keyDown, keyCode: 49, flags: ctrlOptDown,
                         isARepeat: false, timestamp: 62.00, voice: combo, translate: nil)
            check(v.handle(eventType: .keyUp, keyCode: 49, flags: ctrlOptDown,
                           isARepeat: false, timestamp: 63.00, voice: combo, translate: nil) == .stop,
                  "combo hold release stops and transcribes")
            check(v.phase == .transcribing, "combo is transcribing")
            check(v.handle(eventType: .keyDown, keyCode: 49, flags: ctrlOptDown,
                           isARepeat: false, timestamp: 63.40, voice: combo, translate: nil) == .cancel,
                  "combo press while transcribing cancels")
            check(v.phase == .idle, "combo idle after cancel")
            check(v.handle(eventType: .keyUp, keyCode: 49, flags: ctrlOptDown,
                           isARepeat: false, timestamp: 63.48, voice: combo, translate: nil) == .consume,
                  "combo cancel keyUp consumed")
        }

        // 15. Pressing translate shortcut while voice is transcribing cancels cleanly.
        do {
            var v = VoiceShortcutTracker()
            _ = v.handle(eventType: .flagsChanged, keyCode: 61, flags: rOptDown,
                         isARepeat: false, timestamp: 70.00, voice: rOpt, translate: rCmd)
            _ = v.handle(eventType: .flagsChanged, keyCode: 61, flags: none,
                         isARepeat: false, timestamp: 70.60, voice: rOpt, translate: rCmd)
            check(v.phase == .transcribing, "voice transcribing")
            check(v.handle(eventType: .flagsChanged, keyCode: 54, flags: rCmdDown,
                           isARepeat: false, timestamp: 71.00, voice: rOpt, translate: rCmd) == .cancel,
                  "pressing translate key while voice active cancels")
            check(v.phase == .idle, "idle after other-key cancel")
            check(v.handle(eventType: .flagsChanged, keyCode: 54, flags: none,
                           isARepeat: false, timestamp: 71.08, voice: rOpt, translate: rCmd) == .consume,
                  "release of other key consumed")
        }

        if failures > 0 {
            print("SHORTCUTS TESTS FAILED (\(failures))")
            exit(1)
        }
        print("SHORTCUTS TESTS OK")
    }
}
