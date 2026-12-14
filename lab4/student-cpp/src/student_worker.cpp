#include "broker.hpp"

#include <chrono>
#include <cctype>
#include <cstdint>
#include <limits>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace {

bool nonBlank(const std::string& s) {
    for (unsigned char c : s) {
        if (!std::isspace(c)) return true;
    }
    return false;
}

bool parseAmount(const std::string& s, std::int64_t& out) {
    if (s.empty()) return false;

    std::int64_t value = 0;
    for (unsigned char c : s) {
        if (c < '0' || c > '9') return false;

        int digit = c - '0';
        if (value > (std::numeric_limits<std::int64_t>::max() - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }

    out = value;
    return true;
}

bool validStatus(const std::string& s) {
    return s == "PAID" || s == "PENDING" || s == "CANCELLED";
}

} // namespace

int partition(const std::string& category, int partitions) {
    static const std::unordered_map<std::string, int> index = {
        {"books", 0},
        {"toys", 1},
        {"electronics", 2},
        {"groceries", 3},
        {"clothing", 4},
        {"home", 5},
        {"sports", 6},
        {"beauty", 7},
    };

    int base = 0;
    auto it = index.find(category);
    if (it != index.end()) {
        base = it->second;
    } else {
        std::uint64_t h = 1469598103934665603ULL;
        for (unsigned char c : category) {
            h ^= c;
            h *= 1099511628211ULL;
        }
        base = static_cast<int>(h % 1000003ULL);
    }

    int p = base % partitions;
    if (p < 0) p += partitions;
    return p;
}

void map(const Chunk& chunk, int partitions, int level, Broker& broker) {
    std::unordered_map<std::string, std::int64_t> localSums;

    for (const std::string& raw : chunk.rows) {
        auto fields = split(raw, ',');

        if (fields.size() != 4) {
            broker.dlq(raw);
            continue;
        }

        std::int64_t amount = 0;
        if (!nonBlank(fields[0]) ||
            !nonBlank(fields[1]) ||
            !parseAmount(fields[2], amount) ||
            !validStatus(fields[3])) {
            broker.dlq(raw);
            continue;
        }

        if (fields[3] != "PAID") {
            continue;
        }

        const std::string& orderId = fields[0];
        const std::string& category = fields[1];

        if (level == 1) {
            std::string key = chunk.id + ":" + orderId;
            broker.append(::partition(category, partitions), key, category, amount);
        } else {
            localSums[category] += amount;
        }
    }

    if (level >= 2) {
        for (const auto& [category, sum] : localSums) {
            std::string key = chunk.id + ":" + category;
            broker.append(::partition(category, partitions), key, category, sum);
        }
    }

    broker.ack(chunk.tag);
}

void reduce(int part, int level, Broker& broker) {
    (void)level;

    int offset = broker.offset(part);
    std::unordered_map<std::string, std::int64_t> totals;
    std::unordered_set<std::string> seenKeys;

    while (true) {
        Batch batch = broker.read(part, offset, 128);

        if (batch.state == State::WAIT) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }

        if (batch.state == State::END) {
            broker.commit(part, offset);
            break;
        }

        for (const Record& rec : batch.records) {
            if (seenKeys.insert(rec.key).second) {
                totals[rec.category] += rec.value;
            }
            offset = rec.offset + 1;
        }

        broker.commit(part, offset);
    }

    for (const auto& [category, total] : totals) {
        if (total != 0) {
            broker.result(part, category, total);
        }
    }
}