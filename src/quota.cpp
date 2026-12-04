#include "quota.h"

#include <QDateTime>
#include <QVariant>
#include <algorithm>
#include <cmath>

namespace {
qint64 jsonInteger(const QJsonValue &value, qint64 fallback)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return value.toInteger(fallback);
#else
    if (!value.isDouble())
        return fallback;
    const auto number = value.toVariant();
    if (number.userType() == QMetaType::LongLong)
        return number.toLongLong();

    const auto real = value.toDouble();
    constexpr double int64Limit = 0x1p63;
    if (!(real >= -int64Limit && real < int64Limit) || std::trunc(real) != real)
        return fallback;
    return static_cast<qint64>(real);
#endif
}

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
        const auto reset = jsonInteger(data.value("resetsAt"), 0);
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
    const auto credits = result.value("rateLimitResetCredits").toObject();
    const auto count = jsonInteger(credits.value("availableCount"), -1);
    return count >= 0 ? std::optional<qint64>(count) : std::nullopt;
}

QString quotaColor(double remaining)
{
    if (remaining <= 10) return QStringLiteral("#F27D82");
    if (remaining <= 20) return QStringLiteral("#F59B69");
    if (remaining <= 40) return QStringLiteral("#F1BF73");
    return QStringLiteral("#78D8B1");
}

QuotaResetDisplay quotaResetDisplay(std::optional<qint64> resetAt, qint64 now)
{
    const auto reset = resetAt ? QDateTime::fromSecsSinceEpoch(*resetAt) : QDateTime{};
    if (!reset.isValid())
        return {QStringLiteral("—"), QStringLiteral("—"), QStringLiteral("重置时间：—")};

    const auto date = reset.date();
    const bool today = date == QDateTime::fromSecsSinceEpoch(now).date();
    const auto day = today
        ? QStringLiteral("今天")
        : QStringLiteral("%1 月 %2 日").arg(date.month()).arg(date.day());
    const auto clock = reset.toString("HH:mm");
    const auto time = today ? clock : reset.toString("M/d HH:mm");
    const auto description = QStringLiteral("%1 %2 重置").arg(day, clock);
    if (*resetAt <= now)
        return {time, QStringLiteral("等待更新"), description + QStringLiteral(" · 等待更新")};

    const auto remaining = *resetAt - now;
    const auto countdown = remaining >= 86400
        ? QStringLiteral("%1 天 %2 小时").arg(remaining / 86400).arg(remaining / 3600 % 24)
        : QStringLiteral("%1:%2:%3").arg(remaining / 3600, 2, 10, QChar('0'))
            .arg(remaining / 60 % 60, 2, 10, QChar('0')).arg(remaining % 60, 2, 10, QChar('0'));
    return {time, countdown, description + QStringLiteral(" · 距离重置 ") + countdown};
}

QString resetDescription(std::optional<qint64> resetAt, qint64 now)
{
    return quotaResetDisplay(resetAt, now).description;
}
