// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <xkb.h>
#include <wayland/display.h>
#include <QScopedValueRollback>
#include <QSet>
#include <functional>

// KWin updates XKB before dispatching a key to its filters. Filtering just
// the second key leaks the first key and both modifier masks to the client.
class RemoteChord final : public KWin::InputEventFilter {
    using Event = KWin::KeyboardKeyEvent;
    std::optional<Event> pending;
    QPointer<KWin::Window> origin;
    QSet<quint32> consumed;
    bool replaying = false;

    static bool meta(quint32 key) { return key == KEY_LEFTMETA || key == KEY_RIGHTMETA; }
    static bool control(quint32 key) { return key == KEY_LEFTCTRL || key == KEY_RIGHTCTRL; }
    bool sameWindow() const { return origin && origin == KWin::workspace()->activeWindow(); }

    void replay(bool released)
    {
        if (!pending) return;
        auto event = *pending;
        pending.reset();
        if (!sameWindow() || !unlocked()) return;
        QScopedValueRollback guard(replaying, true);
        auto xkb = KWin::input()->keyboard()->xkb();
        xkb->updateKey(event.nativeScanCode, State::Pressed);
        // Re-enter at the filter stage only. The physical press was already
        // tracked by KWin, so processKey() would account for it twice.
        KWin::input()->processFilters(&KWin::InputEventFilter::keyboardKey, &event);
        xkb->forwardModifiers();
        if (released) xkb->updateKey(event.nativeScanCode, State::Released);
    }

public:
    std::function<bool()> injecting;
    std::function<void(KWin::Window *, bool)> begin;
    std::function<void()> release;
    std::function<void()> latch;

    RemoteChord() : InputEventFilter(KWin::InputFilterOrder::ScreenEdge) {}
    bool held() const { return !consumed.isEmpty(); }

    void focusChanged()
    {
        if (pending) {
            consumed.insert(pending->nativeScanCode);
            pending.reset();
        }
    }

    bool keyboardKey(Event *e) override
    {
        if (replaying || injecting()) return false;
        const auto key = e->nativeScanCode;
        const bool pressed = e->state == State::Pressed;
        const bool released = e->state == State::Released;
        auto keyboard = KWin::input()->keyboard();
        auto xkb = keyboard->xkb();
        // A release can be consumed by the screen locker. A fresh press
        // must never inherit an earlier sequence.
        if (pressed) {
            const auto down = keyboard->pressedKeys();
            consumed.removeIf([&](quint32 k) { return k == key || !down.contains(k); });
            if (pending && (!down.contains(pending->nativeScanCode) || pending->nativeScanCode == key))
                pending.reset();
        }
        if (consumed.contains(key)) {
            if (released) {
                consumed.remove(key);
                if (meta(key) || control(key)) release();
            }
            return true;
        }
        if (pressed && held() && (meta(key) || control(key))) {
            consumed.insert(key);
            keyboard->addFilteredKey(key);
            xkb->updateKey(key, State::Released);
            return true;
        }
        if (pressed && held() && (key == KEY_LEFTSHIFT || key == KEY_RIGHTSHIFT)) {
            consumed.insert(key);
            keyboard->addFilteredKey(key);
            xkb->updateKey(key, State::Released);
            latch();
            return true;
        }
        if (pending) {
            const auto first = pending->nativeScanCode;
            if (first == key && !released) return true;
            if (pressed && sameWindow() && ((meta(first) && control(key)) || (control(first) && meta(key)))) {
                pending.reset();
                consumed.insert(first);
                consumed.insert(key);
                keyboard->addFilteredKey(first);
                keyboard->addFilteredKey(key);
                xkb->updateKey(key, State::Released);
                begin(origin, e->modifiers.testFlag(Qt::ShiftModifier));
                return true;
            }
            replay(first == key && released);
            e->serial = KWin::waylandServer()->display()->nextSerial();
            e->modifiers = xkb->modifiers();
            e->modifiersRelevantForGlobalShortcuts = xkb->modifiersRelevantForGlobalShortcuts(key);
            return false;
        }
        if (!pressed || held() || (!meta(key) && !control(key))) return false;
        auto w = KWin::workspace()->activeWindow();
        if (!w || !w->isNormalWindow() || !remote(w) || !unlocked()) return false;
        const auto mods = e->modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
        if (mods != (meta(key) ? Qt::MetaModifier : Qt::ControlModifier)) return false;
        origin = w;
        pending = *e;
        pending->device = nullptr;
        xkb->updateKey(key, State::Released);
        return true;
    }

    bool pointerButton(KWin::PointerButtonEvent *e) override
    {
        if (pending) {
            replay(false);
            e->modifiers = KWin::input()->keyboard()->modifiers();
            e->modifiersRelevantForShortcuts = KWin::input()->keyboard()->modifiersRelevantForGlobalShortcuts();
        }
        return false;
    }

    bool pointerAxis(KWin::PointerAxisEvent *e) override
    {
        if (pending) {
            replay(false);
            e->modifiers = KWin::input()->keyboard()->modifiers();
            e->modifiersRelevantForGlobalShortcuts = KWin::input()->keyboard()->modifiersRelevantForGlobalShortcuts();
        }
        return false;
    }
};
