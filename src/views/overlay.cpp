#include "overlay.h"
#include "quotarow.h"
#include "ui_overlay.h"
#include "ui_resetradardialog.h"
#include "viewmodels/quotaviewmodel.h"

#include <QApplication>
#include <QDialog>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QSignalBlocker>
#include <QTextBrowser>
#include <QWindow>

#include <utility>

namespace {
void showRadarPosts(QTextBrowser &browser, const QuotaViewState &state)
{
    if (!state.resetRadar) {
        browser.setPlainText(state.resetRadarLoading ? QStringLiteral("正在查询推文")
                                                    : QStringLiteral("推文暂不可用"));
        return;
    }
    if (state.resetRadar->isEmpty()) {
        browser.setPlainText(QStringLiteral("暂无推文"));
        return;
    }

    QString html;
    for (const auto &post : *state.resetRadar) {
        const auto time = post.postedAt.toLocalTime().toString("yyyy/MM/dd HH:mm");
        auto text = post.text.toHtmlEscaped();
        text.replace('\n', QStringLiteral("<br>"));
        QString link;
        if (!post.url.isEmpty()) {
            link = QStringLiteral("　<a style=\"color:#8fc9f0;\" href=\"%1\">查看原文</a>")
                       .arg(post.url.toString(QUrl::FullyEncoded).toHtmlEscaped());
        }
        html += QStringLiteral("<p><b>%1</b>%2<br>%3</p>").arg(time, link, text);
    }
    browser.setHtml(html);
}

bool canPositionWindow()
{
    return !QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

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

QPixmap glyphPixmap(Glyph glyph, const QSize &size, const QWidget &widget)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return glyphIcon(glyph).pixmap(size, widget.devicePixelRatioF());
#else
    return glyphIcon(glyph).pixmap(widget.windowHandle(), size);
#endif
}

QPoint mouseGlobalPosition(const QMouseEvent &event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event.globalPosition().toPoint();
#else
    return event.globalPos();
#endif
}
}

Overlay::Overlay(QuotaViewModel &viewModel)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      m_ui(std::make_unique<Ui::Overlay>()),
      m_viewModel(viewModel)
{
    m_ui->setupUi(this);
    setAttribute(Qt::WA_TranslucentBackground);
    m_ui->titleBar->installEventFilter(this);
    m_ui->mark->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_ui->title->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_ui->mark->setPixmap(glyphPixmap(Glyph::Monitor, QSize(18, 18), *this));
    m_ui->refresh->setIcon(glyphIcon(Glyph::Refresh));
    m_ui->grip->setPixmap(glyphPixmap(Glyph::Resize, QSize(12, 12), *this));
    m_ui->grip->installEventFilter(this);
    initTray();

    connect(m_ui->fold, &QPushButton::clicked, this, [this] {
        switch (m_viewMode) {
        case ViewMode::Compact:
            m_viewMode = ViewMode::Standard;
            break;
        case ViewMode::Standard:
            m_viewMode = ViewMode::Details;
            break;
        case ViewMode::Details:
            m_viewMode = ViewMode::Compact;
            break;
        }
        updateViewMode();
        updateQuotaView();
        fitCard();
        keepOnScreen();
        m_saveGeometryTimer.start();
    });
    connect(m_ui->poolPicker, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        m_viewModel.selectPool(m_ui->poolPicker->currentData().toString());
    });
    connect(m_ui->refresh, &QPushButton::clicked, &viewModel, &QuotaViewModel::refresh);
    connect(m_ui->signIn, &QPushButton::clicked, &viewModel, &QuotaViewModel::signIn);
    connect(m_ui->showRecentPosts, &QPushButton::clicked, this, &Overlay::showResetRadar);
    connect(&viewModel, &QuotaViewModel::stateChanged, this, &Overlay::updateQuotaView);
    connect(&viewModel, &QuotaViewModel::countdownsChanged, this, &Overlay::updateCountdowns);
    connect(&viewModel, &QuotaViewModel::resetForecastChanged, this, &Overlay::updateResetForecast);
    updateResetForecast();

    m_saveGeometryTimer.setSingleShot(true);
    m_saveGeometryTimer.setInterval(300);
    connect(&m_saveGeometryTimer, &QTimer::timeout, this, &Overlay::saveWindowPlacement);
    connect(qApp, &QGuiApplication::screenRemoved, this, [this] {
        QTimer::singleShot(0, this, &Overlay::keepOnScreen);
    });
    restoreWindowPlacement();
}

Overlay::~Overlay()
{
    saveWindowPlacement();
}

void Overlay::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_viewModel.setResetForecastVisible(m_viewMode == ViewMode::Details);
}

void Overlay::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    m_viewModel.setResetForecastVisible(false);
    if (m_resetRadarDialog)
        m_resetRadarDialog->hide();
}

void Overlay::initTray()
{
    auto *menu = new QMenu(this);
    menu->addAction("显示悬浮窗", this, [this] { show(); raise(); });
    const bool hasTray = QSystemTrayIcon::isSystemTrayAvailable();
    if (hasTray)
        menu->addAction("隐藏到托盘", this, &QWidget::hide);
    menu->addAction("刷新额度", &m_viewModel, &QuotaViewModel::refresh);
    menu->addAction("切换透明度", this, [this] {
        setWindowOpacity(windowOpacity() > 0.9 ? 0.82 : 1.0);
        m_settings.setValue("opacity", windowOpacity());
    });
    menu->addSeparator();
    menu->addAction("退出", qApp, &QApplication::quit);

    const auto icon = glyphIcon(Glyph::Monitor);
    setWindowIcon(icon);
    m_tray.setIcon(icon);
    m_tray.setToolTip("Codex 用量");
    m_tray.setContextMenu(menu);
    if (hasTray)
        m_tray.show();
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, [this, menu](const QPoint &position) {
        menu->popup(mapToGlobal(position));
    });
    connect(&m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger)
            isVisible() ? hide() : show();
    });
}

void Overlay::restoreWindowPlacement()
{
    m_preferredWidth = qMax(CompactMinWidth, m_settings.value("windowWidth", DefaultWidth).toInt());
    m_compactHeight = qMax(0, m_settings.value("compactHeight", 0).toInt());
    m_standardHeight = qMax(0, m_settings.value("standardHeight", 0).toInt());
    m_detailsHeight = qMax(0, m_settings.value("expandedHeight", 0).toInt());
    m_viewMode = m_settings.value("expanded", false).toBool() ? ViewMode::Standard : ViewMode::Compact;
    bool validMode = false;
    const int savedMode = m_settings.value("viewMode").toInt(&validMode);
    if (validMode && savedMode >= static_cast<int>(ViewMode::Compact)
        && savedMode <= static_cast<int>(ViewMode::Details)) {
        m_viewMode = static_cast<ViewMode>(savedMode);
    }
    updateViewMode();
    setWindowOpacity(m_settings.value("opacity", 1.0).toDouble());
    updateQuotaView();
    fitCard();
    if (canPositionWindow()) {
        const auto available = QGuiApplication::primaryScreen()->availableGeometry();
        const auto position = m_settings.value("position",
            QPoint(available.right() - width() - 18, available.top() + 24)).toPoint();
        move(position);
        fitCard();
        keepOnScreen();
    }
    m_placementReady = true;
}

void Overlay::moveEvent(QMoveEvent *event)
{
    QWidget::moveEvent(event);
    if (m_placementReady && canPositionWindow())
        m_saveGeometryTimer.start();
}

bool Overlay::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_ui->titleBar && event->type() == QEvent::MouseButtonPress
        && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton && windowHandle()) {
        if (windowHandle()->startSystemMove())
            return true;
    }
    if (watched == m_ui->grip) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton) {
                m_resizing = true;
                m_dragStart = mouseGlobalPosition(*mouse);
                m_dragSize = size();
                return true;
            }
        } else if (m_resizing && event->type() == QEvent::MouseMove) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const auto delta = mouseGlobalPosition(*mouse) - m_dragStart;
            const QSize requested(m_dragSize.width() + delta.x(), m_dragSize.height() + delta.y());
            m_preferredWidth = qMax(CompactMinWidth, requested.width());
            auto &height = preferredHeight();
            height = qMax(0, requested.height());
            fitCard();
            m_preferredWidth = width();
            height = this->height();
            m_saveGeometryTimer.start();
            return true;
        } else if (m_resizing && event->type() == QEvent::MouseButtonRelease) {
            if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
                m_resizing = false;
                saveWindowPlacement();
                return true;
            }
        } else if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide) {
            m_resizing = false;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void Overlay::saveWindowPlacement()
{
    if (canPositionWindow())
        m_settings.setValue("position", pos());
    m_settings.setValue("windowWidth", m_preferredWidth);
    m_settings.setValue("compactHeight", m_compactHeight);
    m_settings.setValue("standardHeight", m_standardHeight);
    m_settings.setValue("expandedHeight", m_detailsHeight);
    m_settings.setValue("viewMode", static_cast<int>(m_viewMode));
    m_settings.sync();
}

void Overlay::keepOnScreen()
{
    if (!canPositionWindow())
        return;
    auto *display = QGuiApplication::screenAt(pos());
    if (!display)
        display = QGuiApplication::screenAt(frameGeometry().center());
    const auto available = (display ? display : QGuiApplication::primaryScreen())->availableGeometry();
    const auto origin = display ? pos() : available.topLeft() + QPoint(24, 24);
    move(qBound(available.left(), origin.x(), qMax(available.left(), available.right() + 1 - width())),
         qBound(available.top(), origin.y(), qMax(available.top(), available.bottom() + 1 - height())));
}

void Overlay::fitCard()
{
    const bool compact = m_viewMode == ViewMode::Compact;
    if (compact)
        updateCompactColumns();
    m_ui->windowRows->invalidate();
    m_ui->cardLayout->invalidate();
    m_ui->cardLayout->activate();
    layout()->invalidate();
    layout()->activate();
    auto *display = canPositionWindow() ? QGuiApplication::screenAt(pos()) : screen();
    if (!display)
        display = QGuiApplication::primaryScreen();
    const auto margins = m_ui->cardLayout->contentsMargins() + m_ui->card->contentsMargins();
    int contentWidth = layout()->minimumSize().width();
    for (const auto *row : std::as_const(m_rows))
        contentWidth = qMax(contentWidth, row->contentMinimumWidth() + margins.left() + margins.right());
    const int minWidth = qMax(compact ? CompactMinWidth : ExpandedMinWidth, contentWidth);
    const int targetWidth = qBound(minWidth, m_preferredWidth,
                                   qMax(minWidth, display->availableGeometry().width()));
    const int contentHeight = qMax(layout()->minimumSize().height(),
                                   layout()->totalHeightForWidth(targetWidth));
    const int targetHeight = qBound(contentHeight, preferredHeight(),
                                    qMax(contentHeight, display->availableGeometry().height()));
    if (size() != QSize(targetWidth, targetHeight))
        resize(targetWidth, targetHeight);
}

int &Overlay::preferredHeight()
{
    if (m_viewMode == ViewMode::Compact)
        return m_compactHeight;
    return m_viewMode == ViewMode::Standard ? m_standardHeight : m_detailsHeight;
}

void Overlay::updateCompactColumns()
{
    QuotaRowWidget::CompactColumnWidths columns;
    for (const auto *row : std::as_const(m_rows)) {
        const auto widths = row->compactColumnWidths();
        columns.metric = qMax(columns.metric, widths.metric);
        columns.value = qMax(columns.value, widths.value);
        columns.resetTime = qMax(columns.resetTime, widths.resetTime);
        columns.countdown = qMax(columns.countdown, widths.countdown);
    }
    for (auto *row : std::as_const(m_rows))
        row->setCompactColumnWidths(columns);
}

void Overlay::updateViewMode()
{
    const bool compact = m_viewMode == ViewMode::Compact;
    const bool showDetails = m_viewMode == ViewMode::Details;
    m_ui->fold->setIcon(glyphIcon(showDetails ? Glyph::Up : Glyph::Down));
    const QString label = compact ? QStringLiteral("展开额度")
        : (showDetails ? QStringLiteral("收起悬浮窗") : QStringLiteral("展开详细信息"));
    m_ui->fold->setToolTip(label);
    m_ui->fold->setAccessibleName(label);
    m_ui->title->setText(compact ? "GPT" : "GPT Limit Monitor");
    m_ui->dividerTop->setVisible(!compact);
    m_ui->dividerBottom->setVisible(showDetails);
    m_ui->detailPanel->setVisible(showDetails);
    const int horizontalMargin = compact ? 8 : 13;
    const int verticalMargin = compact ? 6 : 9;
    m_ui->cardLayout->setContentsMargins(horizontalMargin, verticalMargin, horizontalMargin, verticalMargin);
    m_ui->cardLayout->setSpacing(compact ? 3 : 7);
    m_ui->windowRows->setSpacing(compact ? 4 : 7);
    m_viewModel.setResetForecastVisible(showDetails && isVisible());
}

void Overlay::updateQuotaView()
{
    const auto &state = m_viewModel.state();
    const bool compact = m_viewMode == ViewMode::Compact;
    const bool showDetails = m_viewMode == ViewMode::Details;
    updatePoolPicker(state);

    bool layoutChanged = m_rows.size() != state.rows.size();
    while (m_rows.size() > state.rows.size())
        delete m_rows.takeLast();
    for (qsizetype i = 0; i < state.rows.size(); ++i) {
        if (i == m_rows.size()) {
            auto *row = new QuotaRowWidget(m_ui->card);
            m_ui->windowRows->addWidget(row);
            m_rows.append(row);
        }
        layoutChanged = m_rows[i]->updateQuota(state.rows[i], compact) || layoutChanged;
    }

    const bool showPools = state.pools.size() > 1;
    if (showPools == m_ui->poolPicker->isHidden()) {
        m_ui->poolPicker->setVisible(showPools);
        layoutChanged = showDetails || layoutChanged;
    }
    if (m_ui->details->text() != state.details) {
        m_ui->details->setText(state.details);
        layoutChanged = showDetails || layoutChanged;
    }

    const bool showStatus = !state.status.isEmpty() && (showDetails || state.showStatusWhenCollapsed);
    layoutChanged = state.showSignIn == m_ui->signIn->isHidden()
        || showStatus == m_ui->status->isHidden() || layoutChanged;
    if (m_ui->status->text() != state.status) {
        m_ui->status->setText(state.status);
        layoutChanged = showStatus || layoutChanged;
    }
    m_ui->status->setVisible(showStatus);
    m_ui->signIn->setVisible(state.showSignIn);
    m_ui->signIn->setEnabled(state.signInEnabled);
    m_ui->refresh->setEnabled(state.refreshEnabled);
    const QString refreshLabel = state.refreshInProgress ? "正在刷新额度" : "立即刷新";
    m_ui->refresh->setToolTip(refreshLabel);
    m_ui->refresh->setAccessibleName(refreshLabel);
    if (m_ui->lastRefresh->text() != state.lastRefresh) {
        m_ui->lastRefresh->setText(state.lastRefresh);
        layoutChanged = true;
    }
    if (layoutChanged)
        fitCard();
}

void Overlay::updatePoolPicker(const QuotaViewState &state)
{
    auto *picker = m_ui->poolPicker;
    bool sameItems = picker->count() == state.pools.size();
    for (int i = 0; sameItems && i < picker->count(); ++i) {
        sameItems = picker->itemData(i).toString() == state.pools[i].id
            && picker->itemText(i) == state.pools[i].title;
    }
    const QSignalBlocker blocker(picker);
    if (!sameItems) {
        picker->clear();
        for (const auto &pool : state.pools)
            picker->addItem(pool.title, pool.id);
    }
    const auto index = picker->findData(state.selectedPoolId);
    if (picker->currentIndex() != index)
        picker->setCurrentIndex(index);
}

void Overlay::updateCountdowns()
{
    const auto &rows = m_viewModel.state().rows;
    bool layoutChanged = false;
    for (qsizetype i = 0; i < m_rows.size(); ++i)
        layoutChanged = m_rows[i]->updateReset(rows[i].reset) || layoutChanged;
    if (layoutChanged)
        fitCard();
}

void Overlay::updateResetForecast()
{
    m_ui->resetForecast->setText(QStringLiteral("公开重置预测（TiboSay）　%1")
                                     .arg(m_viewModel.state().resetForecast));
    if (m_ui->resetForecast->isVisible()) {
        fitCard();
        keepOnScreen();
    }
}

void Overlay::showResetRadar()
{
    if (!m_resetRadarDialog) {
        m_resetRadarDialog = new QDialog(this);
        Ui::ResetRadarDialog dialog;
        dialog.setupUi(m_resetRadarDialog);
        connect(dialog.closeButton, &QPushButton::clicked, m_resetRadarDialog, &QDialog::close);
        const auto updatePosts = [this, browser = dialog.recentPosts] {
            showRadarPosts(*browser, m_viewModel.state());
        };
        connect(&m_viewModel, &QuotaViewModel::resetRadarChanged, m_resetRadarDialog, updatePosts);
        updatePosts();
    }

    m_viewModel.loadResetRadar();
    m_resetRadarDialog->show();
    m_resetRadarDialog->raise();
    m_resetRadarDialog->activateWindow();
}
