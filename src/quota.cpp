#include "quota.h"

#include <QDateTime>
#include <algorithm>

namespace {
void appendPool(QList<QuotaPool> &pools, const QJsonObject &snapshot, const QString &fallbackId)
{
    QuotaPool pool;
    const QString id = snapshot.value("limitId").toString();
    pool.id = id.isEmpty() ? fallbackId : id;
    pool.label = snapshot.value("limitName").toString();
    const auto credits = snapshot.value("credits").toObject();
    pool.credits = credits.value("unlimited").toBool()
        ? QStringLiteral("不限") : credits.value("balance").toString();

    for (const auto *key : {"primary", "secondary"}) {
        const auto data = snapshot.value(key).toObject();
        if (!data.value("usedPercent").isDouble())
            continue;
        const auto reset = data.value("resetsAt").toInteger();
        pool.windows.append(QuotaWindow{
            data.value("windowDurationMins").toInt(),
            100.0 - std::clamp(data.value("usedPercent").toDouble(), 0.0, 100.0),
            reset > 0 ? std::optional<qint64>(reset) : std::nullopt
        });
    }
    std::stable_sort(pool.windows.begin(), pool.windows.end(),
                     [](const auto &a, const auto &b) { return a.minutes < b.minutes; });
    if (!pool.windows.isEmpty() || !pool.credits.isEmpty())
        pools.append(pool);
}
}

QList<QuotaPool> parseQuota(const QJsonObject &result)
{
    QList<QuotaPool> pools;
    const auto byId = result.value("rateLimitsByLimitId").toObject();
    if (byId.contains("codex"))
        appendPool(pools, byId.value("codex").toObject(), QStringLiteral("codex"));
    for (auto it = byId.begin(); it != byId.end(); ++it) {
        if (it.key() != QStringLiteral("codex"))
            appendPool(pools, it.value().toObject(), it.key());
    }
    if (pools.isEmpty())
        appendPool(pools, result.value("rateLimits").toObject(), QStringLiteral("codex"));
    return pools;
}

std::optional<qint64> availableResets(const QJsonObject &result)
{
    const auto count = result.value("rateLimitResetCredits").toObject()
                           .value("availableCount").toInteger(-1);
    return count >= 0 ? std::optional<qint64>(count) : std::nullopt;
}

QString quotaColor(double remaining)
{
    if (remaining <= 10) return QStringLiteral("#F27D82");
    if (remaining <= 20) return QStringLiteral("#F59B69");
    if (remaining <= 40) return QStringLiteral("#F1BF73");
    return QStringLiteral("#78D8B1");
}

QString resetDescription(std::optional<qint64> resetAt, qint64 now)
{
    if (!resetAt)
        return QStringLiteral("重置时间：—");
    const auto reset = QDateTime::fromSecsSinceEpoch(*resetAt);
    if (!reset.isValid())
        return QStringLiteral("重置时间：—");

    const auto date = reset.date();
    const auto day = date == QDateTime::fromSecsSinceEpoch(now).date()
        ? QStringLiteral("今天")
        : QStringLiteral("%1 月 %2 日").arg(date.month()).arg(date.day());
    const auto time = QStringLiteral("%1 %2 重置").arg(day, reset.toString("HH:mm"));
    const auto remaining = *resetAt - now;
    if (remaining <= 0)
        return time + QStringLiteral(" · 等待更新");

    const auto countdown = remaining >= 86400
        ? QStringLiteral("%1 天 %2 小时").arg(remaining / 86400).arg(remaining / 3600 % 24)
        : QStringLiteral("%1:%2:%3").arg(remaining / 3600, 2, 10, QChar('0'))
            .arg(remaining / 60 % 60, 2, 10, QChar('0')).arg(remaining % 60, 2, 10, QChar('0'));
    return time + QStringLiteral(" · 距离重置 ") + countdown;
}
