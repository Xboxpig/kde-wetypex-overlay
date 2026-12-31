// SPDX-License-Identifier: GPL-3.0-or-later
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QSocketNotifier>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <unistd.h>
int main(int argc,char **argv){
    qputenv("QT_QPA_PLATFORM","wayland");
    qputenv("QT_WAYLAND_SHELL_INTEGRATION","layer-shell");
    qputenv("QT_IM_MODULE","none");
    qputenv("QT_QUICK_BACKEND","software");
    QGuiApplication app(argc,argv);
    QQmlApplicationEngine engine;
    engine.loadData(R"QML(
import QtQuick
import org.kde.layershell as LS
Window {
    id: bar
    property string words: ""
    property bool detached: false
    property string phase: "正在听写"
    flags: Qt.FramelessWindowHint | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
    color: "transparent"
    width: Math.min(Screen.width-32, Math.max(265, line.implicitWidth+100))
    height: 138
    LS.Window.scope: "wetypexoverlay"
    LS.Window.layer: LS.Window.LayerOverlay
    LS.Window.anchors: LS.Window.AnchorBottom
    LS.Window.keyboardInteractivity: LS.Window.KeyboardInteractivityNone
    LS.Window.activateOnShow: false
    LS.Window.exclusionZone: -1
    LS.Window.wantsToBeOnActiveScreen: true
    visible: true
    Rectangle {
        width: parent.width-4; height: 56; x: 2; y: 2
        radius: 18; color: "#f51b202a"; border.color: "#665c7285"
        Row {
            anchors.verticalCenter: parent.verticalCenter; x: 18; spacing: 3
            Repeater {
                model: 5
                Rectangle {
                    required property int index
                    anchors.verticalCenter: parent.verticalCenter
                    width: 3; height: 6; radius: 1.5; color: bar.detached ? "#ffcb72" : "#58ebba"
                    SequentialAnimation on height {
                        loops: Animation.Infinite
                        NumberAnimation { to: 15+(index*7)%14; duration: 170+index*34 }
                        NumberAnimation { to: 5; duration: 210 }
                    }
                }
            }
        }
        Text {
            id: line
            anchors.verticalCenter: parent.verticalCenter
            x: 61; width: parent.width-80; elide: Text.ElideLeft
            color: "white"; font.pixelSize: 18; textFormat: Text.PlainText
            text: (bar.detached ? "仅复制 · " : "") + (bar.words || bar.phase)
        }
    }
}
)QML");
    if(engine.rootObjects().isEmpty())return 1;
    auto window=engine.rootObjects().first();
    QByteArray pending;
    QSocketNotifier notify(0,QSocketNotifier::Read);
    QObject::connect(&notify,&QSocketNotifier::activated,&app,[&]{
        char buf[8192]; auto n=read(0,buf,sizeof buf);
        if(n<=0){app.quit();return;}
        pending.append(buf,n);
        int i;
        while((i=pending.indexOf('\n'))>=0){
            auto o=QJsonDocument::fromJson(pending.left(i)).object();
            pending.remove(0,i+1);
            window->setProperty("words",o["text"].toString());
            window->setProperty("phase",o["phase"].toString());
            window->setProperty("detached",o["detached"].toBool());
        }
    });
    return app.exec();
}
