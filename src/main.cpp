#include "quota.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStringList>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

namespace {
enum class Glyph { Down, Up, Refresh, Monitor, Resize };

QIcon glyphIcon(Glyph glyph)
{
    QPixmap pixmap(36, 36);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(glyph == Glyph::Monitor ? QColor("#78d8b1") : QColor("#c5c6c9"),
                  1.55, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (glyph == Glyph::Down || glyph == Glyph::Up) {
        const int y = glyph == Glyph::Down ? 7 : 11;
        const QPointF arrow[] = {{5, qreal(y)}, {9, qreal(18 - y)}, {13, qreal(y)}};
        p.drawPolyline(arrow, 3);
    } else if (glyph == Glyph::Refresh) {
        p.drawArc(QRectF(3.4, 3.4, 11.2, 11.2), 42 * 16, 263 * 16);
        const QPointF arrow[] = {{14.7, 3.4}, {14.7, 7}, {11, 7}};
        p.drawPolyline(arrow, 3);
    } else if (glyph == Glyph::Resize) {
        p.drawLine(QPointF(5, 14), QPointF(14, 5));
        p.drawLine(QPointF(10, 14), QPointF(14, 10));
    } else {
        p.drawRoundedRect(QRectF(2.6, 2.6, 12.8, 12.8), 3, 3);
        const QPointF line[] = {{4.6, 10}, {7.2, 7.8}, {9.7, 10.5}, {13.4, 6.5}};
        p.drawPolyline(line, 4);
    }
    return QIcon(pixmap);
}

QFrame *divider()
{
    auto *line = new QFrame;
    line->setObjectName("divider");
    line->setFixedHeight(1);
    return line;
}

struct QuotaRow {
    int minutes;
    QLabel *name;
    QLabel *value;
    QProgressBar *bar;
    QLabel *countdown;
    QString color;
    std::optional<qint64> resetAt;
};
}

class Overlay final : public QWidget
{
public:
    Overlay() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
    {
        setWindowTitle("GPT Limit Monitor");
        setAttribute(Qt::WA_TranslucentBackground);
        setStyleSheet(
            "QWidget{color:#e9e9eb;font:9pt 'Microsoft YaHei UI';}"
            "QFrame#card{background:#202123;border:1px solid #414247;border-radius:16px;}"
            "QFrame#divider{background:#3e4044;border:0;}"
            "QLabel#title{font:700 13pt 'Segoe UI';color:#f3f3f4;}"
            "QLabel#muted{color:#c0c1c5;}"
            "QLabel#metric{font-weight:600;}"
            "QPushButton,QComboBox{background:#2b2d30;border:1px solid #45474c;"
            "border-radius:5px;padding:3px 7px;}"
            "QPushButton#icon{background:transparent;border:1px solid transparent;padding:0;}"
            "QPushButton:hover,QPushButton#icon:hover{background:#333539;}"
            "QPushButton#icon:focus{border-color:#777981;}"
            "QProgressBar{border:0;background:#414347;border-radius:3px;}"
            "QMenu{background:#252628;border:1px solid #45474c;}"
            "QMenu::item:selected{background:#3a3c40;}");

        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSizeConstraint(QLayout::SetNoConstraint);
        auto *card = new QFrame;
        card->setObjectName("card");
        outer->addWidget(card);
        auto *layout = new QVBoxLayout(card);
        layout->setContentsMargins(13, 9, 13, 9);
        layout->setSpacing(7);
        titleBar = new QWidget;
        titleBar->setCursor(Qt::SizeAllCursor);
        titleBar->installEventFilter(this);
        auto *header = new QHBoxLayout(titleBar);
        header->setContentsMargins(0, 0, 0, 0);
        auto *mark = new QLabel;
        mark->setAttribute(Qt::WA_TransparentForMouseEvents);
        mark->setPixmap(glyphIcon(Glyph::Monitor).pixmap(QSize(18, 18), devicePixelRatioF()));
        header->addWidget(mark);
        auto *title = new QLabel("GPT Limit Monitor");
        title->setObjectName("title");
        title->setAttribute(Qt::WA_TransparentForMouseEvents);
        header->addWidget(title, 1);
        layout->addWidget(titleBar);
        layout->addWidget(divider());

        windowRows = new QVBoxLayout;
        windowRows->setSpacing(7);
        layout->addLayout(windowRows);
        layout->addWidget(divider());

        detailPanel = new QWidget;
        auto *detailLayout = new QVBoxLayout(detailPanel);
        detailLayout->setContentsMargins(0, 2, 0, 0);
        poolPicker = new QComboBox;
        poolPicker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        poolPicker->setMinimumContentsLength(16);
        detailLayout->addWidget(poolPicker);
        details = new QLabel;
        details->setObjectName("muted");
        details->setWordWrap(true);
        details->setTextFormat(Qt::PlainText);
        detailLayout->addWidget(details);
        layout->addWidget(detailPanel);
        status = new QLabel;
        status->setObjectName("muted");
        status->setWordWrap(true);
        layout->addWidget(status);
        layout->addStretch();

        auto *buttons = new QHBoxLayout;
        buttons->setSpacing(4);
        lastRefresh = new QLabel("最近刷新：—");
        lastRefresh->setObjectName("muted");
        refresh = iconButton(Glyph::Refresh, "立即刷新");
        fold = iconButton(Glyph::Down, "展开详细信息");
        grip = new QLabel;
        grip->setFixedSize(15, 20);
        grip->setPixmap(glyphIcon(Glyph::Resize).pixmap(QSize(15, 15), devicePixelRatioF()));
        grip->setAlignment(Qt::AlignBottom | Qt::AlignRight);
        grip->setCursor(Qt::SizeFDiagCursor);
        grip->setToolTip("拖动调整窗口大小");
        grip->setAccessibleName("调整窗口大小");
        grip->installEventFilter(this);
        signIn = new QPushButton("用 ChatGPT 登录");
        layout->addWidget(signIn, 0, Qt::AlignLeft);
        buttons->addWidget(lastRefresh, 1);
        buttons->addWidget(refresh);
        buttons->addWidget(fold);
        buttons->addWidget(grip);
        layout->addLayout(buttons);

        auto *menu = new QMenu(this);
        menu->addAction("显示悬浮窗", this, [this] { show(); raise(); });
        const bool hasTray = QSystemTrayIcon::isSystemTrayAvailable();
        if (hasTray)
            menu->addAction("隐藏到托盘", this, [this] { QWidget::hide(); });
        menu->addAction("刷新额度", this, [this] { refreshNow(); });
        menu->addAction("切换透明度", this, [this] {
            setWindowOpacity(windowOpacity() > 0.9 ? 0.82 : 1.0);
            settings.setValue("opacity", windowOpacity());
        });
        menu->addSeparator();
        menu->addAction("退出", qApp, &QApplication::quit);
        const auto appIcon = glyphIcon(Glyph::Monitor);
        setWindowIcon(appIcon);
        tray.setIcon(appIcon);
        tray.setToolTip("Codex 用量");
        tray.setContextMenu(menu);
        if (hasTray)
            tray.show();
        setContextMenuPolicy(Qt::CustomContextMenu);
        connect(this, &QWidget::customContextMenuRequested, this, [this, menu](const QPoint &position) {
            menu->popup(mapToGlobal(position));
        });
        connect(&tray, &QSystemTrayIcon::activated, this, [this](auto reason) {
            if (reason == QSystemTrayIcon::Trigger)
                isVisible() ? QWidget::hide() : show();
        });
        connect(fold, &QPushButton::clicked, this, [this] {
            expanded = !expanded;
            updateExpandedView();
            updateActions();
            fitCard();
            keepOnScreen();
            saveGeometryTimer.start();
        });
        connect(poolPicker, &QComboBox::currentIndexChanged, this, [this] { syncQuotaView(); });
        connect(refresh, &QPushButton::clicked, this, [this] { refreshNow(); });
        connect(signIn, &QPushButton::clicked, this, [this] {
            loginPending = true;
            setStatus("正在打开官方登录");
            request("account/login/start", {{"type","chatgpt"}, {"useHostedLoginSuccessPage",true}});
        });
        connect(&server, &QProcess::started, this, [this] {
            request("initialize", {{"clientInfo", QJsonObject{
                {"name","codex_quota_overlay"},{"title","Codex Quota Overlay"},{"version","0.1.0"}
            }}});
        });
        connect(&server, &QProcess::readyReadStandardOutput, this, [this] { drain(); });
        connect(&server, &QProcess::readyReadStandardError, this, [this] { server.readAllStandardError(); });
        connect(&server, &QProcess::errorOccurred, this, [this](auto error) {
            if (error == QProcess::FailedToStart)
                disconnected("无法启动 Codex");
        });
        connect(&server, &QProcess::finished, this, [this] {
            if (shuttingDownServer) {
                shuttingDownServer = false;
                updateActions();
            } else {
                disconnected("Codex 已断开");
            }
        });
        deadline.setSingleShot(true);
        connect(&deadline, &QTimer::timeout, this, [this] {
            shuttingDownServer = true;
            disconnected("Codex 查询超时");
            server.kill();
        });
        timer.setInterval(1000);
        connect(&timer, &QTimer::timeout, this, [this] { tick(); });
        timer.start();

        saveGeometryTimer.setSingleShot(true);
        saveGeometryTimer.setInterval(300);
        connect(&saveGeometryTimer, &QTimer::timeout, this, [this] { saveWindowPlacement(); });
        connect(qApp, &QGuiApplication::screenRemoved, this, [this] {
            QTimer::singleShot(0, this, [this] { keepOnScreen(); });
        });
        preferredWidth = qMax(MinWidth, settings.value("windowWidth", 328).toInt());
        compactHeight = qMax(0, settings.value("compactHeight", 0).toInt());
        expandedHeight = qMax(0, settings.value("expandedHeight", 0).toInt());
        expanded = settings.value("expanded", false).toBool();
        updateExpandedView();
        setWindowOpacity(settings.value("opacity", 1.0).toDouble());
        syncQuotaView();
        fitCard();
        const auto available = QGuiApplication::primaryScreen()->availableGeometry();
        const auto position = settings.value("position",
            QPoint(available.right() - width() - 18, available.top() + 24)).toPoint();
        move(position);
        fitCard();
        keepOnScreen();
        placementReady = true;
        QTimer::singleShot(0, this, [this] { refreshNow(); });
    }

    ~Overlay() override
    {
        saveWindowPlacement();
        server.disconnect(this);
        if (server.state() != QProcess::NotRunning) {
            server.closeWriteChannel();
            if (!server.waitForFinished(300)) {
                server.kill();
                server.waitForFinished(500);
            }
        }
    }

protected:
    void moveEvent(QMoveEvent *event) override
    {
        QWidget::moveEvent(event);
        if (placementReady)
            saveGeometryTimer.start();
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (watched == titleBar && event->type() == QEvent::MouseButtonPress
            && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton && windowHandle()) {
            if (windowHandle()->startSystemMove())
                return true;
        }
        if (watched == grip) {
            if (event->type() == QEvent::MouseButtonPress) {
                const auto *mouse = static_cast<QMouseEvent *>(event);
                if (mouse->button() == Qt::LeftButton) {
                    resizing = true;
                    dragStart = mouse->globalPosition().toPoint();
                    dragSize = size();
                    return true;
                }
            } else if (resizing && event->type() == QEvent::MouseMove) {
                const auto *mouse = static_cast<QMouseEvent *>(event);
                const auto delta = mouse->globalPosition().toPoint() - dragStart;
                const QSize requested(dragSize.width() + delta.x(), dragSize.height() + delta.y());
                preferredWidth = qMax(MinWidth, requested.width());
                auto &height = expanded ? expandedHeight : compactHeight;
                height = qMax(0, requested.height());
                fitCard();
                preferredWidth = width();
                height = this->height();
                saveGeometryTimer.start();
                return true;
            } else if (resizing && event->type() == QEvent::MouseButtonRelease) {
                if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
                    resizing = false;
                    saveWindowPlacement();
                    return true;
                }
            } else if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide) {
                resizing = false;
            }
        }
        return QWidget::eventFilter(watched, event);
    }

private:
    static constexpr int MinWidth = 290;

    void updateExpandedView()
    {
        fold->setIcon(glyphIcon(expanded ? Glyph::Up : Glyph::Down));
        const QString label = expanded ? "收起详细信息" : "展开详细信息";
        fold->setToolTip(label);
        fold->setAccessibleName(label);
        detailPanel->setVisible(expanded);
    }

    void saveWindowPlacement()
    {
        settings.setValue("position", pos());
        settings.setValue("windowWidth", preferredWidth);
        settings.setValue("compactHeight", compactHeight);
        settings.setValue("expandedHeight", expandedHeight);
        settings.setValue("expanded", expanded);
        settings.sync();
    }

    void keepOnScreen()
    {
        auto *display = QGuiApplication::screenAt(pos());
        if (!display)
            display = QGuiApplication::screenAt(frameGeometry().center());
        const auto available = (display ? display : QGuiApplication::primaryScreen())->availableGeometry();
        const auto origin = display ? pos() : available.topLeft() + QPoint(24, 24);
        move(qBound(available.left(), origin.x(), qMax(available.left(), available.right() + 1 - width())),
             qBound(available.top(), origin.y(), qMax(available.top(), available.bottom() + 1 - height())));
    }

    void fitCard()
    {
        auto *cardLayout = detailPanel->parentWidget()->layout();
        cardLayout->invalidate();
        cardLayout->activate();
        layout()->invalidate();
        layout()->activate();
        auto *display = QGuiApplication::screenAt(pos());
        if (!display)
            display = QGuiApplication::primaryScreen();
        const int targetWidth = qBound(MinWidth, preferredWidth,
                                       qMax(MinWidth, display->availableGeometry().width()));
        const int contentHeight = qMax(layout()->minimumSize().height(),
                                       layout()->totalHeightForWidth(targetWidth));
        const int targetHeight = qBound(contentHeight, expanded ? expandedHeight : compactHeight,
                                        qMax(contentHeight, display->availableGeometry().height()));
        if (size() != QSize(targetWidth, targetHeight))
            resize(targetWidth, targetHeight);
    }

    static QPushButton *iconButton(Glyph glyph, const QString &label)
    {
        auto *button = new QPushButton(glyphIcon(glyph), {});
        button->setObjectName("icon");
        button->setFixedSize(28, 26);
        button->setIconSize(QSize(18, 18));
        button->setCursor(Qt::PointingHandCursor);
        button->setToolTip(label);
        button->setAccessibleName(label);
        return button;
    }

    void send(const QJsonObject &value)
    {
        server.write(QJsonDocument(value).toJson(QJsonDocument::Compact) + '\n');
    }

    void request(const QString &method, const QJsonObject &params = {})
    {
        pending = method;
        ++requestId;
        QJsonObject message{{"id",requestId},{"method",method}};
        if (!params.isEmpty())
            message.insert("params", params);
        send(message);
        deadline.start(15000);
        updateActions();
    }

    void refreshNow()
    {
        if (!pending.isEmpty() || loginPending)
            return;
        if (server.state() == QProcess::Starting || shuttingDownServer)
            return;
        if (server.state() == QProcess::NotRunning) {
            const auto exe = QStandardPaths::findExecutable("codex.exe");
            if (exe.isEmpty()) {
                disconnected("找不到 codex.exe，请安装或打开官方 Codex");
                return;
            }
            buffer.clear();
            setStatus("正在连接 Codex");
            server.start(exe, {"app-server", "--stdio"});
            return;
        }
        request("account/read", {{"refreshToken",false}});
    }

    void drain()
    {
        buffer += server.readAllStandardOutput();
        constexpr qsizetype maxFrame = 2 * 1024 * 1024;
        while (true) {
            const auto end = buffer.indexOf('\n');
            if (end < 0 || end > maxFrame)
                break;
            const auto line = buffer.left(end);
            buffer.remove(0, end + 1);
            const auto message = QJsonDocument::fromJson(line).object();
            if (message.value("id").toInt(-1) == requestId && !pending.isEmpty()) {
                const auto method = pending;
                pending.clear();
                deadline.stop();
                handleResponse(method, message);
            } else if (!message.contains("id")) {
                handleNotification(message);
            }
        }
        if (buffer.size() > maxFrame) {
            shuttingDownServer = true;
            disconnected("Codex 响应超出大小限制");
            server.kill();
        }
    }

    void handleResponse(const QString &method, const QJsonObject &message)
    {
        if (message.contains("error")) {
            loginPending = false;
            if (method == "initialize") {
                shuttingDownServer = true;
                disconnected("Codex 接口初始化失败");
                server.kill();
                return;
            }
            recordFailure("Codex 查询失败");
            return;
        }
        const auto result = message.value("result").toObject();
        if (method == "initialize") {
            send({{"method","initialized"}});
            request("account/read", {{"refreshToken",false}});
        } else if (method == "account/read") {
            const auto account = result.value("account").toObject();
            chatgptAccount = account.value("type").toString() == "chatgpt";
            const auto email = account.value("email").toString();
            const auto plan = account.value("planType").toString();
            // Account change notifications and disconnects also invalidate anonymous snapshots.
            const bool accountChanged = !chatgptAccount || email != accountEmail || plan != accountPlan;
            accountEmail = email;
            accountPlan = plan;
            if (accountChanged && updated.isValid())
                clearSnapshot();
            if (chatgptAccount)
                request("account/rateLimits/read");
            else {
                nextPoll = QDateTime::currentSecsSinceEpoch() + 60;
                setStatus(account.isEmpty() ? "请用 ChatGPT 登录" : "当前登录方式不提供订阅额度");
            }
        } else if (method == "account/rateLimits/read") {
            failures = 0;
            pools = parseQuota(result);
            resets = availableResets(result);
            updated = QDateTime::currentDateTime();
            nextPoll = updated.toSecsSinceEpoch() + 60;
            syncPoolPicker();
            const QString message = pools.isEmpty() ? "官方暂未返回额度窗口" : "官方查询";
            const bool statusChanged = status->text() != message;
            if (statusChanged)
                status->setText(message);
            syncQuotaView();
            if (statusChanged && !status->isHidden())
                fitCard();
        } else if (method == "account/login/start") {
            const QUrl url(result.value("authUrl").toString());
            const auto host = url.host();
            const bool official = host == "chatgpt.com" || host.endsWith(".chatgpt.com")
                || host == "openai.com" || host.endsWith(".openai.com");
            if (url.scheme() != "https" || !official || !url.userInfo().isEmpty()
                || !QDesktopServices::openUrl(url)) {
                loginPending = false;
                setStatus("无法打开官方登录页");
            } else {
                loginUntil = QDateTime::currentSecsSinceEpoch() + 300;
                setStatus("请在浏览器完成登录");
            }
        }
        updateActions();
    }

    void handleNotification(const QJsonObject &message)
    {
        const auto method = message.value("method").toString();
        if (method == "account/login/completed" || method == "account/updated") {
            if (pending == "account/rateLimits/read") {
                pending.clear();
                deadline.stop();
            }
            clearSnapshot();
            if (method == "account/login/completed")
                loginPending = false;
            if (pending.isEmpty() && !loginPending)
                refreshNow();
            else
                nextPoll = QDateTime::currentSecsSinceEpoch();
        } else if (method == "account/rateLimits/updated" && chatgptAccount && pending.isEmpty()) {
            // A notification may only carry one pool or a partial window.
            nextPoll = QDateTime::currentSecsSinceEpoch() + 2;
        }
    }

    void clearSnapshot()
    {
        pools.clear();
        resets.reset();
        updated = {};
        syncPoolPicker();
        syncQuotaView();
    }

    void disconnected(const QString &reason)
    {
        pending.clear();
        deadline.stop();
        loginPending = false;
        chatgptAccount = false;
        if (accountEmail.isEmpty())
            clearSnapshot();
        recordFailure(reason);
    }

    void recordFailure(const QString &reason)
    {
        if (nextPoll <= QDateTime::currentSecsSinceEpoch() || failures == 0) {
            failures = qMin(failures + 1, 5);
            nextPoll = QDateTime::currentSecsSinceEpoch() + qMin(15 * (1 << (failures - 1)), 300);
        }
        setStatus(updated.isValid() ? reason + " · 上次查询，仅供参考" : reason);
    }

    void tick()
    {
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (loginPending && pending.isEmpty() && now >= loginUntil) {
            loginPending = false;
            refreshNow();
        }
        if (updated.isValid() && pending.isEmpty() && !loginPending && failures == 0) {
            const auto fetched = updated.toSecsSinceEpoch();
            for (const auto &pool : pools) {
                for (const auto &window : pool.windows) {
                    if (window.resetAt && *window.resetAt > fetched && *window.resetAt <= now)
                        nextPoll = now;
                }
            }
        }
        if (nextPoll && now >= nextPoll && pending.isEmpty() && !loginPending) {
            nextPoll = 0;
            refreshNow();
        }
        updateCountdowns();
    }

    static QString poolTitle(const QuotaPool &pool)
    {
        if (!pool.label.isEmpty())
            return pool.label;
        return pool.id == "codex" ? QStringLiteral("Codex") : pool.id;
    }

    static QString windowTitle(int minutes)
    {
        if (minutes == 300) return QStringLiteral("5 小时额度");
        if (minutes == 10080) return QStringLiteral("每周额度");
        return minutes > 0 ? QStringLiteral("%1 分钟额度").arg(minutes) : QStringLiteral("额度窗口");
    }

    void syncPoolPicker()
    {
        bool sameItems = poolPicker->count() == pools.size();
        for (int i = 0; sameItems && i < poolPicker->count(); ++i) {
            sameItems = poolPicker->itemData(i).toString() == pools[i].id
                && poolPicker->itemText(i) == poolTitle(pools[i]).left(60);
        }
        if (sameItems)
            return;
        const auto selected = poolPicker->currentData();
        const QSignalBlocker blocker(poolPicker);
        poolPicker->clear();
        for (const auto &pool : pools)
            poolPicker->addItem(poolTitle(pool).left(60), pool.id);
        const int index = poolPicker->findData(selected);
        if (index >= 0)
            poolPicker->setCurrentIndex(index);
    }

    void addWindow(int minutes)
    {
        auto *row = new QWidget;
        auto *box = new QVBoxLayout(row);
        box->setContentsMargins(0, 1, 0, 1);
        box->setSpacing(4);
        auto *heading = new QHBoxLayout;
        auto *name = new QLabel(windowTitle(minutes));
        name->setObjectName("metric");
        heading->addWidget(name, 1);
        auto *value = new QLabel;
        heading->addWidget(value);
        box->addLayout(heading);

        auto *bar = new QProgressBar;
        bar->setFixedHeight(6);
        bar->setRange(0, 1000);
        bar->setTextVisible(false);
        bar->setAccessibleName(windowTitle(minutes));
        box->addWidget(bar);

        auto *remaining = new QLabel;
        remaining->setObjectName("muted");
        remaining->setWordWrap(true);
        box->addWidget(remaining);
        rows.append(QuotaRow{minutes, name, value, bar, remaining, {}, std::nullopt});
        windowRows->addWidget(row);
    }

    void updateWindow(QuotaRow &row, const QuotaWindow *entry)
    {
        const auto percent = entry
            ? QString::number(entry->remaining, 'g', 4) + QStringLiteral("%") : QStringLiteral("—");
        if (row.value->text() != percent)
            row.value->setText(percent);
        const int progress = entry ? qRound(entry->remaining * 10) : 0;
        if (row.bar->value() != progress)
            row.bar->setValue(progress);
        const auto color = entry ? quotaColor(entry->remaining) : QStringLiteral("#9b9da2");
        if (row.color != color) {
            row.value->setStyleSheet(QStringLiteral("color:%1;font-size:11pt;font-weight:600;").arg(color));
            row.bar->setStyleSheet(QStringLiteral("QProgressBar::chunk{background:%1;border-radius:3px;}").arg(color));
            row.color = color;
        }
        row.resetAt = entry ? entry->resetAt : std::nullopt;
    }

    void syncQuotaView()
    {
        const int selected = poolPicker->currentIndex();
        const auto *pool = selected >= 0 && selected < pools.size() ? &pools[selected] : nullptr;
        const bool placeholders = (!pool || pool->windows.isEmpty()) && !updated.isValid();
        const qsizetype count = placeholders ? 2 : pool ? pool->windows.size() : 0;
        bool layoutChanged = rows.size() != count;
        while (rows.size() > count) {
            auto *item = windowRows->takeAt(rows.size() - 1);
            rows.removeLast();
            delete item->widget();
            delete item;
        }
        for (qsizetype i = 0; i < count; ++i) {
            const auto *entry = placeholders ? nullptr : &pool->windows[i];
            const int minutes = entry ? entry->minutes : i == 0 ? 300 : 10080;
            if (i == rows.size()) {
                addWindow(minutes);
            } else if (rows[i].minutes != minutes) {
                auto &row = rows[i];
                row.minutes = minutes;
                row.name->setText(windowTitle(minutes));
                row.bar->setAccessibleName(windowTitle(minutes));
            }
            updateWindow(rows[i], entry);
        }
        const bool showPools = pools.size() > 1;
        if (showPools == poolPicker->isHidden()) {
            poolPicker->setVisible(showPools);
            layoutChanged = expanded || layoutChanged;
        }
        detailPanel->setVisible(expanded);
        QStringList extra;
        if (chatgptAccount && !accountPlan.isEmpty() && accountPlan != "unknown") {
            auto plan = accountPlan;
            plan.replace('_', ' ');
            plan[0] = plan[0].toUpper();
            extra.append(QStringLiteral("套餐：%1").arg(plan.left(60)));
        }
        if (pool) {
            extra.append(QStringLiteral("额度池：%1").arg(poolTitle(*pool).left(60)));
            for (const auto &entry : pool->windows) {
                const auto reset = entry.resetAt
                    ? QDateTime::fromSecsSinceEpoch(*entry.resetAt).toString("MM-dd HH:mm")
                    : QStringLiteral("未提供");
                extra.append(QStringLiteral("%1：已用 %2% · 重置 %3")
                    .arg(windowTitle(entry.minutes), QString::number(100 - entry.remaining, 'g', 4), reset));
            }
            if (!pool->credits.isEmpty())
                extra.append(QStringLiteral("额外 credits：%1").arg(pool->credits.left(40)));
        }
        if (resets)
            extra.append(QStringLiteral("可用重置次数：%1").arg(*resets));
        extra.append(QStringLiteral("来源：Codex 官方用量"));
        const auto text = extra.join('\n');
        if (details->text() != text) {
            details->setText(text);
            layoutChanged = expanded || layoutChanged;
        }
        layoutChanged = updateActions() || layoutChanged;
        updateCountdowns();
        if (layoutChanged)
            fitCard();
    }

    void updateCountdowns()
    {
        const auto now = QDateTime::currentSecsSinceEpoch();
        for (const auto &row : rows) {
            const auto text = resetDescription(row.resetAt, now);
            if (row.countdown->text() != text)
                row.countdown->setText(text);
        }
    }

    void setStatus(const QString &message)
    {
        const bool changed = status->text() != message;
        if (changed)
            status->setText(message);
        if (updateActions() || (changed && !status->isHidden()))
            fitCard();
    }

    bool updateActions()
    {
        refresh->setEnabled(!loginPending);
        const bool showSignIn = server.state() == QProcess::Running && !chatgptAccount && !shuttingDownServer;
        const bool showStatus = !status->text().isEmpty() && (expanded || status->text() != "官方查询");
        const bool layoutChanged = showSignIn == signIn->isHidden() || showStatus == status->isHidden();
        signIn->setVisible(showSignIn);
        signIn->setEnabled(pending.isEmpty() && !loginPending);
        status->setVisible(showStatus);
        const auto refreshText = QStringLiteral("最近刷新：%1")
            .arg(updated.isValid() ? updated.toString("HH:mm:ss") : QStringLiteral("—"));
        if (lastRefresh->text() != refreshText)
            lastRefresh->setText(refreshText);
        return layoutChanged;
    }

    QProcess server;
    QTimer deadline, timer, saveGeometryTimer;
    QSettings settings;
    QSystemTrayIcon tray{this};
    QWidget *titleBar, *detailPanel;
    QComboBox *poolPicker;
    QVBoxLayout *windowRows;
    QLabel *details, *status, *lastRefresh, *grip;
    QPushButton *fold, *refresh, *signIn;
    QByteArray buffer;
    QString pending, accountEmail, accountPlan;
    QList<QuotaPool> pools;
    QList<QuotaRow> rows;
    std::optional<qint64> resets;
    QDateTime updated;
    qint64 nextPoll = 0, loginUntil = 0;
    int requestId = 0, failures = 0;
    int preferredWidth = 328, compactHeight = 0, expandedHeight = 0;
    QPoint dragStart;
    QSize dragSize;
    bool placementReady = false, resizing = false;
    bool expanded = false, chatgptAccount = false, loginPending = false, shuttingDownServer = false;
};

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setOrganizationName("LocalTools");
    app.setApplicationName("CodexQuotaOverlay");
    app.setQuitOnLastWindowClosed(!QSystemTrayIcon::isSystemTrayAvailable());
    Overlay overlay;
    overlay.show();
    return app.exec();
}
