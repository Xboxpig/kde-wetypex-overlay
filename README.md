# KDE WeTypeX Overlay

KDE Plasma 6 Wayland 上的全局按住听写。使用本机安装的 WeTypeX 识别语音，Qt Quick 预览条浮在全屏窗口上方，不获取键盘焦点。可在普通应用、Remmina 和 RustDesk 使用。

## 用法

- 按住 Ctrl + Win 说话，两个键可以按任意顺序按下或松开。松开第一个键时结束听写。
- Ctrl + Win + Shift 可切换到持续录音。再次按组合键、空格或 Enter 结束。Esc 取消。
- 窗口保持焦点时，优先用 Wayland text-input v3/v2 提交。远程客户端和没有原生输入接口的应用通过剪贴板与 Ctrl+V 输入。部分终端使用 Ctrl+Shift+V。
- 切换窗口后，预览变黄，听写继续。结束时结果只写入系统剪贴板，即使已经切回原窗口也不会自动输入。鼠标点击、触摸或额外按键也会触发这个保护。锁屏会取消听写。

## 环境

开发环境为 KDE Plasma Wayland、KWin 6.8.4、Qt 6.12、Fcitx5 5.1.19 和 fcitx5-wetypex 3.0.3.697-3。

需要以下依赖。

- 与运行中的 KWin **完整版本匹配**的开发包、C++20、CMake、Ninja、ECM、Qt 6 Quick 和 KWin 的开发依赖。
- KDE LayerShellQt 及其 QML 模块 `org.kde.layershell`、Python 3、Qt 6 的 qdbus6 和 kwriteconfig6。
- 可用的 `/usr/bin/fcitx5-wetypex-voice` 与麦克风。先在 WeTypeX 中验证语音识别。
- 支持合成器对应 data-control 协议的 wl-clipboard。KDE 使用 ext-data-control 时需要 2.3 或更新版本。助手优先使用 `~/.local/bin/wl-copy`，其次查找 PATH。
- 远程会话需允许剪贴板共享，远端文本框需支持 Ctrl+V。

## 构建与安装

这是在合成器进程中运行的原生插件。请检查源码，先在测试会话验证。默认插件路径适用于 Debian 系多架构目录，其他发行版可在配置 CMake 时传入 `-DKWIN_PLUGIN_DIR=/实际的/qt6/plugins/kwin/plugins`。安装到系统目录后，按用户启用。

```bash
cmake -S . -B build -G Ninja
cmake --build build -j "$(nproc)"
python3 -m unittest discover -s tests -v
sudo cmake --install build
qdbus6 org.kde.KWin /Plugins org.kde.KWin.Plugins.LoadPlugin wetypexoverlay
qdbus6 org.kde.KWin /Plugins org.kde.KWin.Plugins.LoadedPlugins | grep -x wetypexoverlay
kwriteconfig6 --file kwinrc --group Plugins --key wetypexoverlayEnabled --type bool true
```

升级 KWin 后请用匹配的开发包重新构建，并在重新登录后验证。替换已加载的插件前先卸载。若当前会话不能重新加载，请注销并重新登录。

## 验证

在两个空白编辑窗口间测试。先让一个窗口保持焦点，确认听写结束只出现一次文字。然后重新听写，中途切换窗口继续说话。松开后两个窗口均应保持原状，手动粘贴应得到整句。最后在远程客户端重复测试。若远程剪贴板传输较慢，可等待同步后手动粘贴。

### Win 键回归测试

保持 KDE 默认的单按 Win 打开应用程序启动器设置。在空白编辑器中分别按 Ctrl → Win 和 Win → Ctrl，每种按法各试两次，分别先松 Ctrl 和先松 Win。四次听写均应只输入一次文字，期间启动器不应弹出。测试前后各单按一次 Win，确认启动器仍能正常打开。

### 远程窗口回归测试

Remmina 和 RustDesk 中，插件暂存先按下的 Ctrl 或 Win。若下一个键组成听写快捷键，两个键的按下、松开和相应的修饰状态都留在本机。其他按键、鼠标点击或滚轮会先恢复暂存的修饰键。单独按下再松开时，客户端会在松开时收到这次按键。

在隔离的 Wayland 测试环境中，可用模拟远程窗口验证协议事件。仅对空白测试客户端开启 WAYLAND_DEBUG，勿记录实际远程会话。使用默认 XKB 修饰键映射，依次测试左 Ctrl+C、左 Win+F11、单按左 Win、四种左 Ctrl+左 Win 听写顺序、再次单按左 Win。每次听写都等待一次 Ctrl+V 完成再进行下一次。将测试客户端的协议输出传给 `python3 tests/check_remote_trace.py`，检查是否多出按键或修饰键状态变化。

## 数据与限制

- 识别方式沿用 WeTypeX 设置。使用在线识别时会将语音交给上游服务。仓库不包含微信输入法引擎、模型或账号数据。
- 最终文字会写入系统剪贴板，可能被 KDE 剪贴板历史、跨设备同步或远程客户端读取。若希望只在本机保留，请检查相关同步设置。
- 插件会跳过 Wayland 明确标为密码、PIN 或敏感内容的输入上下文。部分应用无法准确报告焦点、输入类型或远程光标位置，请避免在敏感输入框使用。
- 全局组合键在普通窗口生效，可能与使用相同修饰键的其他快捷键冲突。插件不跟随 WeTypeX 快捷键改动。录音上限约十分钟，识别服务本身也可能提前结束。
- `main.cpp` 负责快捷键、焦点和上屏，`voice.py` 按会话调用 WeTypeX CLI，`preview.cpp` 通过 Layer Shell 显示预览。预览和助手通过管道传递文字。

## 停用与卸载

```bash
kwriteconfig6 --file kwinrc --group Plugins --key wetypexoverlayEnabled --type bool false
qdbus6 org.kde.KWin /Plugins org.kde.KWin.Plugins.UnloadPlugin wetypexoverlay
```

停用后可在 WeTypeX 设置中开启“显示语音状态面板”。如需卸载文件，核对构建目录中的 `install_manifest.txt`，仅移除其中列出的插件和两个助手文件。

## 许可证

GPL-3.0-or-later，见 [LICENSE](LICENSE)。独立社区项目，与腾讯、KDE 及远程客户端开发团队无隶属关系。
