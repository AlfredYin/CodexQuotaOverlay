#include "codexappserver.h"

#include <QJsonDocument>
#include <QStandardPaths>

CodexAppServer::CodexAppServer(QObject *parent) : QObject(parent)
{
    connect(&m_process, &QProcess::started, this, [this] {
        request(Request::Initialize, "initialize", {{"clientInfo", QJsonObject{
            {"name", "codex_quota_overlay"}, {"title", "Codex Quota Overlay"}, {"version", "0.1.0"}
        }}});
    });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &CodexAppServer::drain);
    connect(&m_process, &QProcess::readyReadStandardError, this, [this] {
        m_process.readAllStandardError();
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            handleDisconnect("无法启动 Codex");
    });
    connect(&m_process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this] {
        if (m_stopping) {
            m_stopping = false;
            emit activityChanged();
        } else {
            handleDisconnect("Codex 已断开");
        }
    });
    m_deadline.setSingleShot(true);
    connect(&m_deadline, &QTimer::timeout, this, [this] {
        stopWithError("Codex 查询超时");
    });
}

CodexAppServer::~CodexAppServer()
{
    m_process.disconnect(this);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.closeWriteChannel();
        if (!m_process.waitForFinished(300)) {
            m_process.kill();
            m_process.waitForFinished(500);
        }
    }
}

bool CodexAppServer::isBusy() const
{
    return m_pending.has_value() || m_process.state() == QProcess::Starting || m_stopping;
}

bool CodexAppServer::isRunning() const
{
    return m_process.state() == QProcess::Running && !m_stopping;
}

void CodexAppServer::refreshAccount()
{
    if (isBusy())
        return;
    if (m_process.state() == QProcess::NotRunning) {
#ifdef Q_OS_WIN
        const auto executableName = QStringLiteral("codex.exe");
#else
        const auto executableName = QStringLiteral("codex");
#endif
        const auto exe = QStandardPaths::findExecutable(executableName);
        if (exe.isEmpty()) {
            handleDisconnect(QStringLiteral("找不到 %1，请安装 Codex CLI 并将其加入 PATH")
                                 .arg(executableName));
            return;
        }
        m_buffer.clear();
        emit connecting();
        m_process.start(exe, {"app-server", "--stdio"});
        return;
    }
    request(Request::Account, "account/read", {{"refreshToken", false}});
}

void CodexAppServer::readQuota()
{
    request(Request::Quota, "account/rateLimits/read");
}

void CodexAppServer::startLogin()
{
    request(Request::Login, "account/login/start", {
        {"type", "chatgpt"}, {"useHostedLoginSuccessPage", true}
    });
}

void CodexAppServer::send(const QJsonObject &message)
{
    m_process.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void CodexAppServer::request(Request kind, const QString &method, const QJsonObject &params)
{
    m_pending = kind;
    ++m_requestId;
    QJsonObject message{{"id", m_requestId}, {"method", method}};
    if (!params.isEmpty())
        message.insert("params", params);
    send(message);
    m_deadline.start(15000);
    emit activityChanged();
}

void CodexAppServer::drain()
{
    m_buffer += m_process.readAllStandardOutput();
    constexpr qsizetype maxFrame = 2 * 1024 * 1024;
    while (!m_stopping) {
        const auto end = m_buffer.indexOf('\n');
        if (end < 0 || end > maxFrame)
            break;
        const auto line = m_buffer.left(end);
        m_buffer.remove(0, end + 1);
        const auto message = QJsonDocument::fromJson(line).object();
        if (m_pending && message.value("id").toInt(-1) == m_requestId) {
            const auto kind = *m_pending;
            m_pending.reset();
            m_deadline.stop();
            handleResponse(kind, message);
        } else if (!message.contains("id")) {
            handleNotification(message.value("method").toString());
        }
    }
    if (!m_stopping && m_buffer.size() > maxFrame)
        stopWithError("Codex 响应超出大小限制");
}

void CodexAppServer::handleResponse(Request kind, const QJsonObject &message)
{
    if (message.contains("error")) {
        if (kind == Request::Initialize)
            stopWithError("Codex 接口初始化失败");
        else
            emit requestFailed("Codex 查询失败");
        return;
    }

    const auto result = message.value("result").toObject();
    switch (kind) {
    case Request::Initialize:
        send({{"method", "initialized"}});
        refreshAccount();
        break;
    case Request::Account: {
        const auto account = result.value("account").toObject();
        emit accountRead({
            !account.isEmpty(),
            account.value("type").toString() == "chatgpt",
            account.value("email").toString(),
            account.value("planType").toString()
        });
        break;
    }
    case Request::Quota:
        emit quotaRead(parseQuota(result), availableResets(result));
        break;
    case Request::Login:
        emit loginStarted(QUrl(result.value("authUrl").toString()));
        break;
    }
}

void CodexAppServer::handleNotification(const QString &method)
{
    if (method == "account/login/completed" || method == "account/updated") {
        if (m_pending == Request::Account || m_pending == Request::Quota) {
            m_pending.reset();
            m_deadline.stop();
        }
        emit accountChanged(method == "account/login/completed");
    } else if (method == "account/rateLimits/updated" && !m_pending) {
        // 通知可能只包含部分额度，交给 ViewModel 安排完整查询。
        emit quotaChanged();
    }
}

void CodexAppServer::handleDisconnect(const QString &reason)
{
    m_pending.reset();
    m_deadline.stop();
    emit disconnected(reason);
}

void CodexAppServer::stopWithError(const QString &reason)
{
    m_stopping = true;
    handleDisconnect(reason);
    m_process.kill();
}
