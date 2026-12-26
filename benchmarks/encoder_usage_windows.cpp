// SPDX-License-Identifier: GPL-2.0-or-later

#include "encoder_usage.hpp"

#include "capture_measurement.hpp"

#include <windows.h>

#include <pdh.h>
#include <pdhmsg.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace sentiment::benchmark {

// Windows's handles
struct EncoderUsage::Query {
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER counter = nullptr;
};

// every process's counters are asked for, as those of an encoder only appear once it is used
EncoderUsage::EncoderUsage(std::uint32_t process_id)
    : process_id_{process_id}
    , query_{std::make_unique<Query>()}
{
    if (::PdhOpenQueryW(nullptr, 0, &query_->query) == ERROR_SUCCESS &&
        ::PdhAddEnglishCounterW(query_->query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &query_->counter) ==
            ERROR_SUCCESS) {
        ::PdhCollectQueryData(query_->query);
    }
}

// closing the query closes its counter
EncoderUsage::~EncoderUsage()
{
    if (query_->query != nullptr) {
        ::PdhCloseQuery(query_->query);
    }
}

// a percentage needs two collections, so it is always the time since the one before
std::optional<double> EncoderUsage::read()
{
    if (query_->counter == nullptr || ::PdhCollectQueryData(query_->query) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    DWORD size = 0;
    DWORD count = 0;
    if (::PdhGetFormattedCounterArrayW(query_->counter, PDH_FMT_DOUBLE, &size, &count, nullptr) != PDH_MORE_DATA) {
        return std::nullopt;
    }
    // the names follow the items in the same memory
    std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> items(size / sizeof(PDH_FMT_COUNTERVALUE_ITEM_W) + 1);
    if (::PdhGetFormattedCounterArrayW(query_->counter, PDH_FMT_DOUBLE, &size, &count, items.data()) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    std::optional<double> busiest;
    for (DWORD i = 0; i < count; ++i) {
        // the names are plain ASCII
        std::string name;
        for (const wchar_t* c = items[i].szName; *c != L'\0'; ++c) {
            name += static_cast<char>(*c);
        }
        if (counts_encoding_of(name, process_id_) && items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA) {
            busiest = std::max(busiest.value_or(0), items[i].FmtValue.doubleValue);
        }
    }
    return busiest;
}

} // namespace sentiment::benchmark
