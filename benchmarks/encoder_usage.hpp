// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <memory>
#include <optional>

namespace sentiment::benchmark {

// how busy the graphics card's video encoder is with one process, as Task Manager shows it
class EncoderUsage {
public:
    // begins to count; without the counters there is nothing to read
    explicit EncoderUsage(std::uint32_t process_id);

    ~EncoderUsage();

    EncoderUsage(const EncoderUsage&) = delete;
    EncoderUsage& operator=(const EncoderUsage&) = delete;

    // the percentage since the last read, of the busiest encoder if there are several; empty if
    // Windows doesn't say
    std::optional<double> read();

private:
    struct Query;

    std::uint32_t process_id_;
    std::unique_ptr<Query> query_;
};

} // namespace sentiment::benchmark
