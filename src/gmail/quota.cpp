// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "quota.h"

#include <algorithm>

namespace KStream::Gmail
{

QuotaBudget::QuotaBudget(Clock clock)
    : m_clock(std::move(clock))
    , m_updated(m_clock())
{
}

std::chrono::milliseconds QuotaBudget::reserve(int units)
{
    const auto now = m_clock();
    const std::chrono::duration<double> elapsed = now - m_updated;
    m_available = std::min(UnitsPerSecond, m_available + (elapsed.count() * UnitsPerSecond));
    m_updated = now;
    // Going negative is the reservation: later callers wait behind this debt.
    m_available -= units;
    if (m_available >= 0) {
        return std::chrono::milliseconds(0);
    }
    return std::chrono::ceil<std::chrono::milliseconds>(std::chrono::duration<double>(-m_available / UnitsPerSecond));
}

}
