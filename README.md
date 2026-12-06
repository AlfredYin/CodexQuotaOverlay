# Codex 用量悬浮窗

Windows 和 Linux 桌面悬浮窗，显示官方返回的额度窗口、剩余百分比、重置时刻和倒计时。折叠时每条额度用一行展示，跨天的重置时刻会显示日期。两种额度使用相同的四色分档，剩余 40%、20%、10% 时分别切换为暖黄、暖橙和柔和红。点击右上角箭头依次切换极简、常规额度和完整详情。完整详情可查看套餐、切换额度池，以及查看官方返回的额外 credits 或可用重置次数。

运行时，Windows 启动 `bin\CodexQuotaOverlay.exe`，Linux 启动 `bin/CodexQuotaOverlay`。请安装 Codex CLI，并确保启动悬浮窗的环境能从 `PATH` 找到 Windows 的 `codex.exe` 或 Linux 的 `codex`。若显示未登录，点“用 ChatGPT 登录”，在浏览器完成官方登录。 [Codex CLI 安装文档](https://learn.chatgpt.com/docs/codex/cli)

拖动顶部可移动窗口，拖动右下角斜线可调整宽高。有系统托盘时，可从托盘恢复隐藏的窗口、调透明度和退出。程序按用户保存宽度、各视图的高度和透明度。在 Windows 和 X11 下也会保存窗口位置。Wayland 下的位置由合成器管理，置顶、透明度和托盘效果取决于桌面环境。 [Qt 窗口行为](https://doc.qt.io/qt-6/application-windows.html#wayland-peculiarities)

程序通过标准输入输出连接官方 Codex App Server。自动刷新间隔约 60 秒，重置倒计时每秒本地刷新。服务不可用时，若本次运行已确认账户，会将上一次查询时间和额度标成“仅供参考”。账户变化时清除快照。凭据由 Codex 管理。

三种视图的左下角均显示最近一次成功刷新时间。查询进行时，刷新按钮暂时不可用，底部同时显示“刷新中”和上次成功时间。诊断日志 `app-server.log` 位于应用的本地数据目录（`QStandardPaths::AppLocalDataLocation`），记录 UTC 时间、失败阶段、错误码和进程退出状态。Linux 默认路径为 `~/.local/share/LocalTools/CodexQuotaOverlay/app-server.log`。

完整详情会查询 TiboSay 的公开重置预测，显示本地时区的预测范围和未来 24 小时概率。完整详情可见时每 5 分钟更新，预测窗口结束时会提前查询。当前账户的额度和倒计时以官方 App Server 为准。 [接口实测](docs/quota-reset-api-test.md)

点击完整详情里的「最近 20 条推文」可查看 TiboSay 收录的最新推文和发布时间，也可以打开原文。

## 构建

### Windows

在 Visual Studio 2022 的 x64 开发者命令行中，使用 CMake 3.21 或更高版本、Ninja、Windows x64 的 MSVC Qt 6.5 或更高版本。把示例的 Qt 路径替换成实际目录。

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:\Qt\6.11.1\msvc2022_64
cmake --build build
set "PATH=C:\Qt\6.11.1\msvc2022_64\bin;%PATH%"
ctest --test-dir build --output-on-failure
cmake --install build --prefix "%CD%\portable"
```

### Linux

在 Linux 桌面环境中使用支持 C++17 的编译器、CMake 3.21 或更高版本。CMake 优先使用 Qt 6.5 或更高版本，也支持 Qt 5.15。如果 Qt 装在自定义目录，配置时加上 `-DCMAKE_PREFIX_PATH=/实际的/Qt/安装目录`。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/portable"
./portable/bin/CodexQuotaOverlay
```

如果要明确使用本机的 Qt 5.15.2，可以指定该 Kit 的安装目录并使用独立构建目录。Qt Creator 中也可以选 Qt 5.15.2 Kit，并在 CMake 配置中设置 `CMAKE_DISABLE_FIND_PACKAGE_Qt6=ON`。

```sh
cmake -S . -B build-qt5 -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/opt/Qt/5.15.2/gcc_64 \
  -DCMAKE_DISABLE_FIND_PACKAGE_Qt6=ON
cmake --build build-qt5 --parallel
ctest --test-dir build-qt5 --output-on-failure
./build-qt5/CodexQuotaOverlay
```

Qt 5 构建的安装步骤只复制可执行文件，运行时使用该 Kit 的 Qt 动态库和平台插件。

Windows 和 Linux 分别在各自的平台上构建和安装。Linux 安装目录需要在系统库兼容的发行版上运行。 [Qt 运行依赖部署](https://doc.qt.io/qt-6.5/qt-generate-deploy-app-script.html)

便携包内的 Qt 库按其许可证提供。分发时保留相应许可证并履行 Qt 的许可义务。
