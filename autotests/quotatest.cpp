// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gmail/quota.h"

#include <QTest>

using namespace std::chrono_literals;
using KStream::Gmail::QuotaBudget;

class QuotaTest : public QObject
{
    Q_OBJECT

private:
    std::chrono::steady_clock::time_point m_now;

    [[nodiscard]] QuotaBudget budget()
    {
        return QuotaBudget([this] {
            return m_now;
        });
    }

private Q_SLOTS:
    void oneSecondOfUnitsGoesAtOnce()
    {
        auto quota = budget();
        QCOMPARE(quota.reserve(250), 0ms);
    }

    void overBudgetWaitsForTheRefill()
    {
        auto quota = budget();
        QCOMPARE(quota.reserve(250), 0ms);
        QCOMPARE(quota.reserve(10), 40ms);
    }

    void reservationsQueueInOrder()
    {
        auto quota = budget();
        QCOMPARE(quota.reserve(250), 0ms);
        QCOMPARE(quota.reserve(10), 40ms);
        QCOMPARE(quota.reserve(10), 80ms);
    }

    void refillsOverTime()
    {
        auto quota = budget();
        QCOMPARE(quota.reserve(250), 0ms);
        m_now += 1s;
        QCOMPARE(quota.reserve(250), 0ms);
    }

    void idleTimeSavesAtMostOneSecond()
    {
        auto quota = budget();
        m_now += 10s;
        QCOMPARE(quota.reserve(500), 1000ms);
    }
};

QTEST_GUILESS_MAIN(QuotaTest)
#include "quotatest.moc"
