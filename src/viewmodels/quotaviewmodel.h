#pragma once

#include "quota.h"
#include "services/resetforecastservice.h"

#include <QDateTime>
#include <QObject>
#include <QTimer>

class CodexAppServer;
class QUrl;
struct CodexAccount;

struct QuotaRowState
{
    QString title;
    QString shortTitle;
    QString percent;
    int progress;
    QString color;
    QuotaResetDisplay reset;
};

struct QuotaPoolOption
{
    QString id;
    QString title;
};

struct QuotaViewState
{
    QList<QuotaPoolOption> pools;
    QString selectedPoolId;
    QList<QuotaRowState> rows;
    QString details;
    QString status;
    QString lastRefresh;
    QString resetForecast = QStringLiteral("正在查询");
    std::optional<QList<ResetRadarPost>> resetRadar;
    bool resetRadarLoading = true;
    bool showStatusWhenCollapsed = true;
    bool showSignIn = false;
    bool signInEnabled = false;
    bool refreshEnabled = true;
    bool refreshInProgress = false;
};

class QuotaViewModel final : public QObject
{
    Q_OBJECT

public:
    QuotaViewModel(CodexAppServer &server, ResetForecastService &forecastService, QObject *parent = nullptr);

    const QuotaViewState &state() const;
    void refresh();
    void signIn();
    void selectPool(const QString &id);
    void setResetForecastVisible(bool visible);
    void loadResetRadar();

signals:
    void stateChanged();
    void countdownsChanged();
    void resetForecastChanged();
    void resetRadarChanged();

private:
    void onAccountRead(const CodexAccount &account);
    void onQuotaRead(const QList<QuotaPool> &pools, std::optional<qint64> resets);
    void onLoginStarted(const QUrl &url);
    void onAccountChanged(bool loginCompleted);
    void onDisconnected(const QString &reason);
    void recordFailure(const QString &reason);
    void clearSnapshot();
    void tick();
    void refreshResetForecast();
    void updateResetForecast(const QDateTime &now);

    const QuotaPool *selectedPool() const;
    void refreshPresentation();
    bool updateCountdowns(qint64 now);
    void setStatus(const QString &message, bool onlyWhenExpanded = false);
    void publishState();

private:
    CodexAppServer &m_server;
    ResetForecastService &m_forecastService;
    QTimer m_timer;
    QuotaViewState m_state;
    QList<QuotaPool> m_pools;
    std::optional<qint64> m_resets;
    QDateTime m_updated;
    QDateTime m_nextForecastPoll;
    std::optional<ResetForecast> m_forecast;
    QString m_accountEmail;
    QString m_accountPlan;
    qint64 m_nextPoll = 0;
    qint64 m_loginUntil = 0;
    int m_failures = 0;
    bool m_chatgptAccount = false;
    bool m_loginPending = false;
    bool m_forecastVisible = false;
    bool m_forecastReceived = false;
};
