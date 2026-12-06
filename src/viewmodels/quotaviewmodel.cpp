#include "quotaviewmodel.h"
#include "services/codexappserver.h"

#include <QDesktopServices>
#include <QStringList>

#include <algorithm>
#include <utility>

namespace {
QString poolTitle(const QuotaPool &pool)
{
    if (!pool.label.isEmpty())
        return pool.label;
    return pool.id == "codex" ? QStringLiteral("Codex") : pool.id;
}

QString windowTitle(int minutes)
{
    if (minutes == 300)
        return QStringLiteral("5 小时额度");
    if (minutes == 10080)
        return QStringLiteral("每周额度");
    return minutes > 0 ? QStringLiteral("%1 分钟额度").arg(minutes) : QStringLiteral("额度窗口");
}

QString shortWindowTitle(int minutes)
{
    if (minutes <= 0)
        return QStringLiteral("—");
    if (minutes % 1440 == 0)
        return QStringLiteral("%1d").arg(minutes / 1440);
    if (minutes % 60 == 0)
        return QStringLiteral("%1h").arg(minutes / 60);
    return QStringLiteral("%1m").arg(minutes);
}
}

QuotaViewModel::QuotaViewModel(CodexAppServer &server, ResetForecastService &forecastService, QObject *parent)
    : QObject(parent), m_server(server), m_forecastService(forecastService)
{
    connect(&server, &CodexAppServer::activityChanged, this, &QuotaViewModel::publishState);
    connect(&server, &CodexAppServer::connecting, this, [this] { setStatus("正在连接 Codex"); });
    connect(&server, &CodexAppServer::accountRead, this, &QuotaViewModel::onAccountRead);
    connect(&server, &CodexAppServer::quotaRead, this, &QuotaViewModel::onQuotaRead);
    connect(&server, &CodexAppServer::loginStarted, this, &QuotaViewModel::onLoginStarted);
    connect(&server, &CodexAppServer::accountChanged, this, &QuotaViewModel::onAccountChanged);
    connect(&server, &CodexAppServer::quotaChanged, this, [this] {
        if (!m_chatgptAccount)
            return;
        const auto notificationPoll = QDateTime::currentSecsSinceEpoch() + 2;
        if (!m_nextPoll || notificationPoll < m_nextPoll)
            m_nextPoll = notificationPoll;
    });
    connect(&server, &CodexAppServer::requestFailed, this, [this](const QString &reason) {
        m_loginPending = false;
        recordFailure(reason);
    });
    connect(&server, &CodexAppServer::disconnected, this, &QuotaViewModel::onDisconnected);
    connect(&forecastService, &ResetForecastService::statusRead, this, [this](const ResetStatus &status) {
        m_forecast = status.forecast;
        m_forecastReceived = true;
        updateResetForecast(QDateTime::currentDateTimeUtc());
        m_state.resetRadar = status.radar;
        m_state.resetRadarLoading = false;
        emit resetRadarChanged();
    });
    connect(&m_timer, &QTimer::timeout, this, &QuotaViewModel::tick);
    m_timer.start(1000);
    refreshPresentation();
    publishState();
}

const QuotaViewState &QuotaViewModel::state() const
{
    return m_state;
}

void QuotaViewModel::refresh()
{
    if (!m_loginPending)
        m_server.refreshAccount();
}

void QuotaViewModel::signIn()
{
    if (m_loginPending || m_chatgptAccount || !m_server.isRunning() || m_server.isBusy())
        return;

    m_loginPending = true;
    setStatus("正在打开官方登录");
    m_server.startLogin();
}

void QuotaViewModel::selectPool(const QString &id)
{
    if (id == m_state.selectedPoolId)
        return;

    m_state.selectedPoolId = id;
    refreshPresentation();
    publishState();
}

void QuotaViewModel::setResetForecastVisible(bool visible)
{
    if (m_forecastVisible == visible)
        return;
    m_forecastVisible = visible;
    if (visible)
        refreshResetForecast();
}

void QuotaViewModel::loadResetRadar()
{
    if (m_state.resetRadar || m_state.resetRadarLoading)
        return;

    m_state.resetRadarLoading = true;
    emit resetRadarChanged();
    refreshResetForecast();
}

void QuotaViewModel::refreshResetForecast()
{
    const auto now = QDateTime::currentDateTimeUtc();
    m_nextForecastPoll = now.addSecs(300);
    updateResetForecast(now);
    m_forecastService.refresh();
}

void QuotaViewModel::updateResetForecast(const QDateTime &now)
{
    if (!m_forecastReceived)
        return;

    QString text;
    if (!m_forecast) {
        text = QStringLiteral("预测暂不可用");
    } else if (m_forecast->windowEndUtc <= now) {
        text = QStringLiteral("预测已过期");
    } else {
        m_nextForecastPoll = qMin(m_nextForecastPoll, m_forecast->windowEndUtc);
        const auto start = m_forecast->windowStartUtc.toLocalTime();
        const auto end = m_forecast->windowEndUtc.toLocalTime();
        const auto endFormat = start.date() == end.date() ? QStringLiteral("HH:mm") : QStringLiteral("M/d HH:mm");
        text = QStringLiteral("%1–%2").arg(start.toString("M/d HH:mm"), end.toString(endFormat));
        if (m_forecast->chance24h)
            text += QStringLiteral("　未来 24 小时 %1%").arg(*m_forecast->chance24h);
    }
    if (m_state.resetForecast != text) {
        m_state.resetForecast = text;
        emit resetForecastChanged();
    }
}

void QuotaViewModel::onAccountRead(const CodexAccount &account)
{
    m_chatgptAccount = account.isChatGpt;
    const bool accountChanged = !m_chatgptAccount || account.email != m_accountEmail
        || account.plan != m_accountPlan;
    m_accountEmail = account.email;
    m_accountPlan = account.plan;
    if (accountChanged && m_updated.isValid())
        clearSnapshot();
    if (m_chatgptAccount) {
        m_server.readQuota();
    } else {
        m_nextPoll = QDateTime::currentSecsSinceEpoch() + 60;
        setStatus(account.signedIn ? "当前登录方式不提供订阅额度" : "请用 ChatGPT 登录");
    }
}

void QuotaViewModel::onQuotaRead(const QList<QuotaPool> &pools, std::optional<qint64> resets)
{
    m_failures = 0;
    m_pools = pools;
    m_resets = resets;
    m_updated = QDateTime::currentDateTime();
    m_nextPoll = m_updated.toSecsSinceEpoch() + 60;
    refreshPresentation();
    if (m_pools.isEmpty())
        setStatus("官方暂未返回额度窗口");
    else
        setStatus("官方查询", true);
}

void QuotaViewModel::onLoginStarted(const QUrl &url)
{
    const auto host = url.host();
    const bool official = host == "chatgpt.com" || host.endsWith(".chatgpt.com")
        || host == "openai.com" || host.endsWith(".openai.com");
    if (url.scheme() != "https" || !official || !url.userInfo().isEmpty()
        || !QDesktopServices::openUrl(url)) {
        m_loginPending = false;
        setStatus("无法打开官方登录页");
        return;
    }
    m_loginUntil = QDateTime::currentSecsSinceEpoch() + 300;
    setStatus("请在浏览器完成登录");
}

void QuotaViewModel::onAccountChanged(bool loginCompleted)
{
    if (loginCompleted)
        m_loginPending = false;
    m_accountEmail.clear();
    m_accountPlan.clear();
    clearSnapshot();
    if (!m_server.isBusy() && !m_loginPending)
        refresh();
    else
        m_nextPoll = QDateTime::currentSecsSinceEpoch();
}

void QuotaViewModel::onDisconnected(const QString &reason)
{
    m_loginPending = false;
    m_chatgptAccount = false;
    if (m_accountEmail.isEmpty())
        clearSnapshot();
    recordFailure(reason);
}

void QuotaViewModel::recordFailure(const QString &reason)
{
    const auto now = QDateTime::currentSecsSinceEpoch();
    if (m_nextPoll <= now || m_failures == 0) {
        m_failures = qMin(m_failures + 1, 5);
        m_nextPoll = now + qMin(15 * (1 << (m_failures - 1)), 300);
    }
    setStatus(m_updated.isValid() ? reason + " · 上次查询，仅供参考" : reason);
}

void QuotaViewModel::clearSnapshot()
{
    m_pools.clear();
    m_resets.reset();
    m_updated = {};
    refreshPresentation();
    publishState();
}

void QuotaViewModel::tick()
{
    const auto now = QDateTime::currentSecsSinceEpoch();
    if (m_loginPending && !m_server.isBusy() && now >= m_loginUntil) {
        m_loginPending = false;
        refresh();
    }
    if (m_updated.isValid() && !m_server.isBusy() && !m_loginPending && m_failures == 0) {
        const auto fetched = m_updated.toSecsSinceEpoch();
        for (const auto &pool : std::as_const(m_pools)) {
            for (const auto &window : pool.windows) {
                if (window.resetAt && *window.resetAt > fetched && *window.resetAt <= now)
                    m_nextPoll = now;
            }
        }
    }
    if (m_nextPoll && now >= m_nextPoll && !m_server.isBusy() && !m_loginPending) {
        m_nextPoll = 0;
        refresh();
    }
    if (updateCountdowns(now))
        emit countdownsChanged();
    if (m_forecastVisible && m_nextForecastPoll <= QDateTime::currentDateTimeUtc())
        refreshResetForecast();
}

const QuotaPool *QuotaViewModel::selectedPool() const
{
    const auto it = std::find_if(m_pools.cbegin(), m_pools.cend(), [this](const QuotaPool &pool) {
        return pool.id == m_state.selectedPoolId;
    });
    return it == m_pools.cend() ? nullptr : &*it;
}

void QuotaViewModel::refreshPresentation()
{
    m_state.pools.clear();
    for (const auto &pool : std::as_const(m_pools))
        m_state.pools.append(QuotaPoolOption{pool.id, poolTitle(pool).left(60)});

    const auto *pool = selectedPool();
    if (!pool && !m_pools.isEmpty())
        pool = &std::as_const(m_pools).front();
    m_state.selectedPoolId = pool ? pool->id : QString{};

    m_state.rows.clear();
    if ((!pool || pool->windows.isEmpty()) && !m_updated.isValid()) {
        for (const auto minutes : {300, 10080}) {
            m_state.rows.append(QuotaRowState{
                windowTitle(minutes), shortWindowTitle(minutes), "—", 0, "#9b9da2", {}
            });
        }
    }

    QStringList details;
    if (m_chatgptAccount && !m_accountPlan.isEmpty() && m_accountPlan != "unknown") {
        auto plan = m_accountPlan;
        plan.replace('_', ' ');
        plan[0] = plan[0].toUpper();
        details.append(QStringLiteral("套餐：%1").arg(plan.left(60)));
    }
    if (pool) {
        details.append(QStringLiteral("额度池：%1").arg(poolTitle(*pool).left(60)));
        for (const auto &entry : pool->windows) {
            const auto title = windowTitle(entry.minutes);
            const auto percent = QString::number(entry.remaining, 'g', 4) + QStringLiteral("%");
            m_state.rows.append(QuotaRowState{
                title, shortWindowTitle(entry.minutes), percent, qRound(entry.remaining * 10), quotaColor(entry.remaining), {}
            });
            const auto reset = entry.resetAt
                ? QDateTime::fromSecsSinceEpoch(*entry.resetAt).toString("MM-dd HH:mm")
                : QStringLiteral("未提供");
            details.append(QStringLiteral("%1：已用 %2% · 重置 %3")
                .arg(title, QString::number(100 - entry.remaining, 'g', 4), reset));
        }
        if (!pool->credits.isEmpty())
            details.append(QStringLiteral("额外 credits：%1").arg(pool->credits.left(40)));
    }
    if (m_resets)
        details.append(QStringLiteral("可用重置次数：%1").arg(*m_resets));
    details.append(QStringLiteral("来源：Codex 官方用量"));
    m_state.details = details.join('\n');
    updateCountdowns(QDateTime::currentSecsSinceEpoch());
}

bool QuotaViewModel::updateCountdowns(qint64 now)
{
    bool changed = false;
    const auto *pool = selectedPool();
    for (qsizetype i = 0; i < m_state.rows.size(); ++i) {
        const auto resetAt = pool && i < pool->windows.size() ? pool->windows[i].resetAt : std::nullopt;
        auto &row = m_state.rows[i];
        const auto display = quotaResetDisplay(resetAt, now);
        if (row.reset.time != display.time || row.reset.countdown != display.countdown
            || row.reset.description != display.description) {
            row.reset = display;
            changed = true;
        }
    }
    return changed;
}

void QuotaViewModel::setStatus(const QString &message, bool onlyWhenExpanded)
{
    m_state.status = message;
    m_state.showStatusWhenCollapsed = !onlyWhenExpanded;
    publishState();
}

void QuotaViewModel::publishState()
{
    const bool canRequest = !m_server.isBusy() && !m_loginPending;
    m_state.refreshEnabled = canRequest;
    m_state.refreshInProgress = m_server.isRefreshing() && !m_loginPending;
    m_state.showSignIn = m_server.isRunning() && !m_chatgptAccount;
    m_state.signInEnabled = canRequest;
    const auto lastSuccess = m_updated.isValid() ? m_updated.toString("HH:mm:ss") : QStringLiteral("—");
    m_state.lastRefresh = (m_state.refreshInProgress
        ? QStringLiteral("刷新中 · 上次 %1") : QStringLiteral("最近刷新：%1")).arg(lastSuccess);
    emit stateChanged();
}
