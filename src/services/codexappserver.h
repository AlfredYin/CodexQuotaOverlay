#pragma once

#include "quota.h"

#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QUrl>

struct CodexAccount
{
    bool signedIn;
    bool isChatGpt;
    QString email;
    QString plan;
};

class CodexAppServer final : public QObject
{
    Q_OBJECT

public:
    explicit CodexAppServer(QObject *parent = nullptr);
    ~CodexAppServer() override;

    bool isBusy() const;
    bool isRunning() const;
    void refreshAccount();
    void readQuota();
    void startLogin();

signals:
    void activityChanged();
    void connecting();
    void accountRead(const CodexAccount &account);
    void quotaRead(const QList<QuotaPool> &pools, std::optional<qint64> resets);
    void loginStarted(const QUrl &url);
    void accountChanged(bool loginCompleted);
    void quotaChanged();
    void requestFailed(const QString &reason);
    void disconnected(const QString &reason);

private:
    enum class Request { Initialize, Account, Quota, Login };

    void send(const QJsonObject &message);
    void request(Request kind, const QString &method, const QJsonObject &params = {});
    void drain();
    void handleResponse(Request kind, const QJsonObject &message);
    void handleNotification(const QString &method);
    void handleDisconnect(const QString &reason);
    void stopWithError(const QString &reason);

private:
    QProcess m_process;
    QTimer m_deadline;
    QByteArray m_buffer;
    std::optional<Request> m_pending;
    int m_requestId = 0;
    bool m_stopping = false;
};
