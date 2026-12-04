#include "codexappserver.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QStandardPaths>

namespace {
void writeDiagnostic(const QString &stage, const QString &diagnostic)
{
    const auto line = QStringLiteral("%1 stage=%2 %3")
        .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs), stage, diagnostic);
    qWarning().noquote() << line;

    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (directory.isEmpty() || !QDir().mkpath(directory))
        return;
    QFile log(QDir(directory).filePath(QStringLiteral("app-server.log")));
    if (log.open(QIODevice::WriteOnly | QIODevice::Append))
        log.write(line.toUtf8() + '\n');
}
}

CodexAppServer::CodexAppServer(QObject *parent) : QObject(parent)
{
    connect(&m_process, &QProcess::started, this, [this] {
        request(Request::Initialize, {{"clientInfo", QJsonObject{
            {"name", "codex_quota_overlay"}, {"title", "Codex Quota Overlay"}, {"version", "0.1.0"}
        }}});
    });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &CodexAppServer::drain);
    connect(&m_process, &QProcess::readyReadStandardError, this, [this] {
        m_process.readAllStandardError();
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (!m_stoppingStage.isEmpty())
            return;
        const auto stage = error == QProcess::FailedToStart ? QStringLiteral("startup") : currentStage();
        writeDiagnostic(stage, QStringLiteral("event=process_error code=%1").arg(static_cast<int>(error)));
        if (error == QProcess::FailedToStart)
            handleDisconnect("无法启动 Codex");
    });
    connect(&m_process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
        [this](int exitCode, QProcess::ExitStatus exitStatus) {
            const bool normalExit = exitStatus == QProcess::NormalExit;
            writeDiagnostic(currentStage(), QStringLiteral("event=process_exit exit_code=%1 exit_status=%2")
                .arg(normalExit ? QString::number(exitCode) : QStringLiteral("unknown"),
                     normalExit ? QStringLiteral("normal") : QStringLiteral("crashed")));
            if (m_stoppingStage.isEmpty()) {
                handleDisconnect("Codex 已断开");
            } else {
                m_stoppingStage.clear();
                emit activityChanged();
            }
        });
    m_deadline.setSingleShot(true);
    connect(&m_deadline, &QTimer::timeout, this, [this] {
        stopWithError("Codex 查询超时", "event=timeout");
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
    return m_pending.has_value() || m_process.state() == QProcess::Starting || !m_stoppingStage.isEmpty();
}

bool CodexAppServer::isRunning() const
{
    return m_process.state() == QProcess::Running && m_stoppingStage.isEmpty();
}

bool CodexAppServer::isRefreshing() const
{
    return m_stoppingStage.isEmpty() && (m_process.state() == QProcess::Starting
        || (m_pending && *m_pending != Request::Login));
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
            writeDiagnostic("startup", "event=executable_missing");
            handleDisconnect(QStringLiteral("找不到 %1，请安装 Codex CLI 并将其加入 PATH")
                                 .arg(executableName));
            return;
        }
        m_buffer.clear();
        emit connecting();
        m_process.start(exe, {"app-server", "--stdio"});
        emit activityChanged();
        return;
    }
    request(Request::Account, {{"refreshToken", false}});
}

void CodexAppServer::readQuota()
{
    request(Request::Quota);
}

void CodexAppServer::startLogin()
{
    request(Request::Login, {
        {"type", "chatgpt"}, {"useHostedLoginSuccessPage", true}
    });
}

QString CodexAppServer::requestMethod(Request kind)
{
    switch (kind) {
    case Request::Initialize:
        return QStringLiteral("initialize");
    case Request::Account:
        return QStringLiteral("account/read");
    case Request::Quota:
        return QStringLiteral("account/rateLimits/read");
    case Request::Login:
        return QStringLiteral("account/login/start");
    }
    return QStringLiteral("unknown");
}

QString CodexAppServer::currentStage() const
{
    if (!m_stoppingStage.isEmpty())
        return m_stoppingStage;
    if (m_pending)
        return requestMethod(*m_pending);
    return m_process.state() == QProcess::Starting ? QStringLiteral("startup") : QStringLiteral("idle");
}

void CodexAppServer::send(const QJsonObject &message)
{
    m_process.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void CodexAppServer::request(Request kind, const QJsonObject &params)
{
    m_pending = kind;
    ++m_requestId;
    QJsonObject message{{"id", m_requestId}, {"method", requestMethod(kind)}};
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
    while (m_stoppingStage.isEmpty()) {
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
    if (m_stoppingStage.isEmpty() && m_buffer.size() > maxFrame)
        stopWithError("Codex 响应超出大小限制", "event=response_too_large");
}

void CodexAppServer::handleResponse(Request kind, const QJsonObject &message)
{
    if (message.contains("error")) {
        const auto code = message.value("error").toObject().value("code");
        const auto diagnostic = QStringLiteral("event=rpc_error code=%1")
            .arg(code.isDouble() ? QString::number(code.toDouble(), 'g', 17) : QStringLiteral("unknown"));
        if (kind == Request::Initialize) {
            stopWithError("Codex 接口初始化失败", diagnostic, requestMethod(kind));
        } else {
            writeDiagnostic(requestMethod(kind), diagnostic);
            emit requestFailed("Codex 查询失败");
        }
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

void CodexAppServer::stopWithError(const QString &reason, const QString &diagnostic, const QString &stage)
{
    m_stoppingStage = stage.isEmpty() ? currentStage() : stage;
    writeDiagnostic(m_stoppingStage, diagnostic);
    handleDisconnect(reason);
    m_process.kill();
}
