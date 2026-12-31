// SPDX-License-Identifier: GPL-3.0-or-later
#include <plugin.h>
#include <input.h>
#include <input_event.h>
#include <keyboard_input.h>
#include <core/inputdevice.h>
#include <workspace.h>
#include <window.h>
#include <wayland_server.h>
#include <wayland/seat.h>
#include <wayland/textinput_v2.h>
#include <wayland/textinput_v3.h>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QDBusConnection>
#include <QDBusMessage>
#include <linux/input-event-codes.h>

using namespace KWin;
using State = KeyboardKeyState;

static bool remote(Window *w)
{
    const auto name = w->resourceClass().toLower().section('.', -1);
    return name == "remmina" || name == "rustdesk";
}

static void osd(const QString &message)
{
    auto m = QDBusMessage::createMethodCall("org.kde.plasmashell", "/org/kde/osdService",
                                           "org.kde.osdService", "showText");
    m << QString("audio-input-microphone") << message;
    QDBusConnection::sessionBus().send(m);
}

static bool unlocked()
{
    return waylandServer() && !waylandServer()->isScreenLocked();
}

#include "remotechord.h"

template<typename T> bool sensitive(T *input)
{
    if (!input || !input->isEnabled()) return false;
    const auto purpose = input->contentPurpose();
    const auto hints = input->contentHints();
    return purpose == TextInputContentPurpose::Password || purpose == TextInputContentPurpose::Pin
        || hints.testFlag(TextInputContentHint::HiddenText) || hints.testFlag(TextInputContentHint::SensitiveData);
}

class Overlay final : public Plugin, public InputEventFilter {
    RemoteChord chordFilter;
    QPointer<Window> target;
    QPointer<QProcess> job;
    quint32 swallowed = 0;
    quint32 shift = 0;
    bool recording = false;
    bool toggle = false;
    bool injecting = false;
    bool detached = false;
    int protocol = 0;

    int currentProtocol() const
    {
        auto seat = waylandServer()->seat();
        if (sensitive(seat->textInputV3()) || sensitive(seat->textInputV2())) return -1;
        if (target && remote(target)) return 0;
        if (seat->textInputV3() && seat->textInputV3()->isEnabled()) return 3;
        if (seat->textInputV2() && seat->textInputV2()->isEnabled()) return 2;
        return 0;
    }

    void cancel()
    {
        recording = toggle = false;
        if (job) job->write("cancel\n");
        job = nullptr;
        target = nullptr;
    }

    // Stay detached even if focus returns before recognition finishes.
    void detach()
    {
        if (!job || detached) return;
        detached = true;
        job->write("detach\n");
    }

    void checkFocus()
    {
        if (!job) return;
        if (!unlocked()) cancel();
        else if (!target || workspace()->activeWindow() != target || currentProtocol() != protocol) detach();
    }

    void pasteKeys()
    {
        const auto app = target->resourceClass().toLower().section('.', -1);
        const bool terminal = app == "konsole" || app == "kitty" || app == "alacritty"
            || app == "gnome-terminal-server" || app == "wezterm" || app == "ghostty";
        auto key = [](int code, State state) {
            input()->keyboard()->processKey(code, state, std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch()));
        };
        injecting = true;
        key(KEY_LEFTCTRL, State::Pressed);
        if (terminal) key(KEY_LEFTSHIFT, State::Pressed);
        key(KEY_V, State::Pressed);
        key(KEY_V, State::Released);
        if (terminal) key(KEY_LEFTSHIFT, State::Released);
        key(KEY_LEFTCTRL, State::Released);
        injecting = false;
    }

    void deliver(const QByteArray &bytes)
    {
        checkFocus();
        if (!job) return;
        auto seat = waylandServer()->seat();
        if (detached || swallowed || input()->keyboard()->modifiers() != Qt::NoModifier) {
            osd("听写已复制到剪贴板");
        } else if (protocol == 3 && bytes.size() <= 3900) {
            seat->textInputV3()->commitString(QString::fromUtf8(bytes));
            seat->textInputV3()->done();
        } else if (protocol == 2 && bytes.size() <= 3900) {
            seat->textInputV2()->commitString(QString::fromUtf8(bytes));
        } else {
            pasteKeys();
        }
        job = nullptr;
        target = nullptr;
    }

    void start(Window *w, bool latched)
    {
        target = w;
        protocol = currentProtocol();
        if (protocol < 0) { target = nullptr; return; }
        recording = true;
        detached = false;
        toggle = latched;
        auto p = new QProcess(this);
        job = p;
        connect(p, &QProcess::readyReadStandardOutput, this, [this,p] {
            while (p->canReadLine()) {
                const auto line = p->readLine().trimmed();
                if (job != p) continue;
                checkFocus();
                if (!job) continue;
                if (line == "final" && !recording) p->write(useRemoteDelay() ? "slow\n" : "copy\n");
                if (line.startsWith("paste ") && !recording) deliver(QByteArray::fromBase64(line.mid(6)));
                if (line == "error") osd("听写未完成，请重试");
                if (line == "changed") osd("剪贴板已更改，跳过粘贴");
            }
        });
        connect(p, &QProcess::finished, this, [this,p] {
            if (job == p) {job = nullptr; target = nullptr; recording = toggle = false;}
            p->deleteLater();
        });
        connect(p, &QProcess::errorOccurred, this, [this,p](auto) {
            if (job == p) {osd("语音助手运行失败"); cancel();}
            p->deleteLater();
        });
        p->start("/usr/bin/python3", {"-I", "/usr/local/lib/wetypexoverlay/voice.py"});
    }

    bool useRemoteDelay() const { return !detached && target && remote(target); }

    void stop()
    {
        if (!job || !recording) return;
        recording = toggle = false;
        job->write("stop\n");
    }

public:
    // Let KGlobalAccel see both modifiers before filtering the chord for clients.
    Overlay() : InputEventFilter(InputFilterOrder::Effects)
    {
        chordFilter.injecting = [this] { return injecting; };
        chordFilter.begin = [this](Window *w, bool latched) {
            if (recording && toggle) stop();
            else if (!job && w) start(w, latched);
        };
        chordFilter.release = [this] { if (!toggle) stop(); };
        chordFilter.latch = [this] { if (recording) toggle = true; };
        input()->installInputEventFilter(&chordFilter);
        input()->installInputEventFilter(this);
        connect(workspace(), &Workspace::windowActivated, this, [this](Window *w) {
            chordFilter.focusChanged();
            if (target != w) detach();
        });
        auto seat = waylandServer()->seat();
        connect(seat, &SeatInterface::focusedKeyboardSurfaceAboutToChange, this, [this] {detach();});
        connect(seat, &SeatInterface::focusedTextInputSurfaceChanged, this, [this] {detach();});
        if (auto v3 = seat->textInputV3()) {
            connect(v3, &TextInputV3Interface::enabledChanged, this, [this] {detach();});
            connect(v3, &TextInputV3Interface::enableRequested, this, [this] {detach();});
        }
        if (auto v2 = seat->textInputV2())
            connect(v2, &TextInputV2Interface::enabledChanged, this, [this] {detach();});
        auto tick = new QTimer(this);
        connect(tick, &QTimer::timeout, this, [this] {checkFocus();});
        tick->start(150);
    }

    ~Overlay() override {cancel();}

    bool pointerButton(PointerButtonEvent *e) override
    {
        if (e->state == PointerButtonState::Pressed) detach();
        return false;
    }

    bool touchDown(TouchDownEvent *) override {detach(); return false;}

    bool keyboardKey(KeyboardKeyEvent *e) override
    {
        if (injecting) return false;
        const auto key = e->nativeScanCode;
        const bool win = key == KEY_LEFTMETA || key == KEY_RIGHTMETA;
        const bool ctrl = key == KEY_LEFTCTRL || key == KEY_RIGHTCTRL;
        const bool isShift = key == KEY_LEFTSHIFT || key == KEY_RIGHTSHIFT;
        if (swallowed && key == swallowed) {
            if (e->state == State::Released) {swallowed = 0; if (!toggle) stop();}
            return true;
        }
        if (shift && key == shift) {
            if (e->state == State::Released) shift = 0;
            return true;
        }
        if (e->state == State::Released && (ctrl || win) && !toggle) stop();
        if (e->state != State::Pressed) return false;
        const auto mods = e->modifiers & (Qt::ShiftModifier | Qt::AltModifier | Qt::ControlModifier | Qt::MetaModifier);
        const auto chord = Qt::ControlModifier | Qt::MetaModifier;
        if (recording && isShift && swallowed && mods == (chord | Qt::ShiftModifier)) {
            shift = key;
            toggle = true;
            return true;
        }
        if (!swallowed && (win || ctrl) && (mods == chord || mods == (chord | Qt::ShiftModifier)) && unlocked()) {
            auto w = workspace()->activeWindow();
            if (recording && toggle) {swallowed = key; stop(); return true;}
            if (!job && w && w->isNormalWindow()) {
                swallowed = key;
                start(w, mods.testFlag(Qt::ShiftModifier));
                return true;
            }
        }
        if (job && key == KEY_ESC) {cancel(); return true;}
        if (job && !win && !ctrl && !isShift) {
            if (toggle && (key == KEY_SPACE || key == KEY_ENTER)) {stop(); return true;}
            detach();
        }
        return false;
    }
};
class Factory : public PluginFactory {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PluginFactory_iid FILE "plugin.json")
    Q_INTERFACES(KWin::PluginFactory)
public:
    std::unique_ptr<Plugin> create() const override {return std::make_unique<Overlay>();}
};
#include "main.moc"
