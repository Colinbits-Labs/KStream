// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <functional>

namespace KStream::Gmail
{

/// Gmail's per-user rate limit of 15,000 quota units a minute, kept as a
/// token bucket: up to one second's worth of units may go out at once, then
/// requests are spaced to the refill rate.
class QuotaBudget
{
public:
    using Clock = std::function<std::chrono::steady_clock::time_point()>;

    static constexpr double UnitsPerSecond = 250;

    explicit QuotaBudget(Clock clock);

    /// Reserves @p units and returns how long to wait before spending them.
    /// Reservations queue in call order, so concurrent requests are spread out
    /// instead of all waking at the same moment.
    [[nodiscard]] std::chrono::milliseconds reserve(int units);

private:
    Clock m_clock;
    double m_available = UnitsPerSecond;
    std::chrono::steady_clock::time_point m_updated;
};

}
