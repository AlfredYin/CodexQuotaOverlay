#include "quota.h"

#include <QDateTime>
#include <QJsonDocument>
#include <cstdio>
#include <limits>

int main()
{
    const auto result = QJsonDocument::fromJson(R"({
      "rateLimits": {"limitId":"codex", "primary":{"usedPercent":0}},
      "rateLimitsByLimitId": {
        "codex": {"primary":{"usedPercent":12.5,"windowDurationMins":10080},
                  "secondary":{"usedPercent":100,"windowDurationMins":300,"resetsAt":1796020569}},
        "optional": {"primary":{"windowDurationMins":300},"secondary":null}
      }
    })").object();
    const auto pools = parseQuota(result);
    if (pools.size() != 1 || pools.front().id != QStringLiteral("codex")
        || pools.front().windows.size() != 2
        || pools.front().windows[0].remaining != 0
        || pools.front().windows[0].resetAt != 1796020569
        || pools.front().windows[1].remaining != 87.5
        || pools.front().windows[1].resetAt.has_value()) {
        std::fputs("Windows must follow duration, while invalid or missing fields stay unknown.\n", stderr);
        return 1;
    }
    const auto legacy = QJsonDocument::fromJson(R"({
      "rateLimits":{"primary":{"usedPercent":25,"windowDurationMins":300},
                    "secondary":null,"credits":{"balance":"0"}},
      "rateLimitResetCredits":{"availableCount":2}
    })").object();
    const auto legacyPools = parseQuota(legacy);
    if (legacyPools.size() != 1 || legacyPools.front().windows.size() != 1
        || legacyPools.front().windows.front().remaining != 75
        || legacyPools.front().credits != QStringLiteral("0")
        || availableResets(legacy) != 2 || availableResets({}).has_value()) {
        std::fputs("Legacy quotas, zero credit balance and reset counts must remain distinct.\n", stderr);
        return 1;
    }
    struct ResetCountCase { const char *json; std::optional<qint64> expected; };
    for (const auto &sample : {
             ResetCountCase{"0", 0},
             ResetCountCase{"2.0", 2},
             ResetCountCase{"9223372036854775807", std::numeric_limits<qint64>::max()},
             ResetCountCase{"9223372036854775808", std::nullopt},
             ResetCountCase{"1.5", std::nullopt},
             ResetCountCase{"\"2\"", std::nullopt},
             ResetCountCase{"-1", std::nullopt},
         }) {
        const auto json = QByteArrayLiteral("{\"rateLimitResetCredits\":{\"availableCount\":")
            + sample.json + "}}";
        if (availableResets(QJsonDocument::fromJson(json).object()) != sample.expected) {
            std::fprintf(stderr, "Unexpected reset count for %s.\n", sample.json);
            return 1;
        }
    }
    struct ColorCase { double remaining; const char *color; };
    for (const auto &sample : {ColorCase{41, "#78D8B1"}, ColorCase{40, "#F1BF73"},
                               ColorCase{20, "#F59B69"}, ColorCase{10, "#F27D82"},
                               ColorCase{0, "#F27D82"}}) {
        if (quotaColor(sample.remaining) != QLatin1String(sample.color)) {
            std::fputs("Remaining quota must use the inclusive threshold colors.\n", stderr);
            return 1;
        }
    }
    const auto now = QDateTime(QDate(2026, 11, 30), QTime(14, 42, 44)).toSecsSinceEpoch();
    const auto today = quotaResetDisplay(now + 17727, now);
    const auto later = quotaResetDisplay(now + 6 * 86400 + 18 * 3600, now);
    const auto expired = quotaResetDisplay(now, now);
    const auto missing = quotaResetDisplay(std::nullopt, now);
    if (today.time != "19:38" || today.countdown != "04:55:27"
        || later.time != "12/7 08:42" || later.countdown != "6 天 18 小时"
        || expired.time != "14:42" || expired.countdown != "等待更新"
        || missing.time != "—" || missing.countdown != "—") {
        std::fputs("Compact quota rows must have both a reset time and countdown.\n", stderr);
        return 1;
    }
    if (resetDescription(now + 17727, now) != QStringLiteral("今天 19:38 重置 · 距离重置 04:55:27")
        || resetDescription(now + 6 * 86400 + 18 * 3600, now)
            != QStringLiteral("12 月 7 日 08:42 重置 · 距离重置 6 天 18 小时")
        || resetDescription(now, now) != QStringLiteral("今天 14:42 重置 · 等待更新")
        || resetDescription(std::nullopt, now) != QStringLiteral("重置时间：—")) {
        std::fputs("Reset display must use local time and preserve pending or missing states.\n", stderr);
        return 1;
    }
}
