#include "schedule.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <queue>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

using lab3::flight;
using lab3::schedule;

struct query { std::string from, to; int day; std::string id; };

struct candidate {
    int64_t price;
    int32_t duration;
    std::vector<int32_t> flights;
};

struct better {
    bool operator()(const candidate& a, const candidate& b) const {
        if (a.price != b.price) return a.price < b.price;
        if (a.duration != b.duration) return a.duration < b.duration;
        return a.flights < b.flights;
    }
};

struct top10 {
    static constexpr int k = 10;
    std::vector<candidate> heap;
    void offer(candidate c) {
        if ((int)heap.size() < k) {
            heap.push_back(std::move(c));
            std::push_heap(heap.begin(), heap.end(), better{});
        } else if (better{}(c, heap.front())) {
            std::pop_heap(heap.begin(), heap.end(), better{});
            heap.back() = std::move(c);
            std::push_heap(heap.begin(), heap.end(), better{});
        }
    }
    std::vector<candidate> sorted() const {
        auto v = heap;
        std::sort(v.begin(), v.end(), better{});
        return v;
    }
};

struct stats {
    int64_t count = 0;
    int64_t first_processed = 0;
    top10 top;
};

struct index {
    std::vector<int32_t> dep, arr, from, to, price;
    std::vector<std::vector<int32_t>> by_from;
    std::unordered_map<uint32_t, std::vector<int32_t>> by_from_to;
    int32_t n_airports = 0;
};

struct world {
    index ix;
    std::unordered_map<std::string, int32_t> aid;
    int32_t id_of(const std::string& c) const {
        auto it = aid.find(c);
        return it == aid.end() ? -1 : it->second;
    }
};

world build_world(const schedule& s) {
    world w;
    const int32_t n = s.n_flights;
    w.ix.dep.resize(n); w.ix.arr.resize(n); w.ix.from.resize(n); w.ix.to.resize(n); w.ix.price.resize(n);
    auto id_of = [&](const std::string& c) {
        auto it = w.aid.find(c);
        if (it != w.aid.end()) return it->second;
        int32_t v = (int32_t)w.aid.size();
        w.aid.emplace(c, v);
        return v;
    };
    for (int32_t i = 0; i < n; ++i) {
        flight f = s.get(i);
        w.ix.dep[i] = f.dep; w.ix.arr[i] = f.arr; w.ix.price[i] = f.base_price;
        w.ix.from[i] = id_of(f.from);
        w.ix.to[i] = id_of(f.to);
    }
    w.ix.n_airports = (int32_t)w.aid.size();
    w.ix.by_from.resize(w.ix.n_airports);
    for (int32_t i = 0; i < n; ++i) {
        w.ix.by_from[w.ix.from[i]].push_back(i);
        uint32_t key = ((uint32_t)w.ix.from[i] << 16) | (uint32_t)w.ix.to[i];
        w.ix.by_from_to[key].push_back(i);
    }
    auto dep = [&](int32_t a, int32_t b) { return w.ix.dep[a] < w.ix.dep[b]; };
    for (auto& v : w.ix.by_from) std::sort(v.begin(), v.end(), dep);
    for (auto& [k, v] : w.ix.by_from_to) std::sort(v.begin(), v.end(), dep);
    return w;
}

struct win {
    const std::vector<int32_t>* v = nullptr;
    size_t lo = 0, hi = 0;
    size_t size() const { return hi - lo; }
    int32_t at(size_t i) const { return (*v)[lo + i]; }
};
win window_of(const index& ix, const std::vector<int32_t>& v, int32_t t1, int32_t t2) {
    auto lo = std::lower_bound(v.begin(), v.end(), t1, [&](int32_t a, int32_t t) { return ix.dep[a] < t; });
    auto hi = std::upper_bound(lo, v.end(), t2, [&](int32_t t, int32_t a) { return t < ix.dep[a]; });
    return win{&v, (size_t)(lo - v.begin()), (size_t)(hi - v.begin())};
}

void process_first(const index& ix, int32_t to_id,
                   std::vector<uint8_t>& visited, std::vector<int32_t>& path,
                   int32_t f1, stats& st) {
    int32_t mid1 = ix.to[f1];
    visited[mid1] = 1;
    path.push_back(f1);
    int32_t p1 = ix.price[f1];
    int32_t dep1 = ix.dep[f1], arr1 = ix.arr[f1];

    if (mid1 == to_id) {
        // FROM -> TO
        st.count++;
        candidate c{p1, arr1 - dep1, path};
        st.top.offer(std::move(c));
    } else {
        // FROM -> X -> TO
        auto it2 = ix.by_from_to.find(((uint32_t)mid1 << 16) | (uint32_t)to_id);
        if (it2 != ix.by_from_to.end()) {
            win w2 = window_of(ix, it2->second, arr1 + 60, arr1 + 360);
            for (size_t k = 0; k < w2.size(); ++k) {
                int32_t f2 = w2.at(k);
                st.count++;
                path.push_back(f2);
                candidate c{p1 + ix.price[f2], ix.arr[f2] - dep1, path};
                st.top.offer(std::move(c));
                path.pop_back();
            }
        }
        // FROM -> X -> Y -> TO
        win w2 = window_of(ix, ix.by_from[mid1], arr1 + 60, arr1 + 360);
        for (size_t k = 0; k < w2.size(); ++k) {
            int32_t f2 = w2.at(k);
            int32_t mid2 = ix.to[f2];
            if (visited[mid2]) continue;
            visited[mid2] = 1;
            path.push_back(f2);
            auto it3 = ix.by_from_to.find(((uint32_t)mid2 << 16) | (uint32_t)to_id);
            if (it3 != ix.by_from_to.end()) {
                win w3 = window_of(ix, it3->second, ix.arr[f2] + 60, ix.arr[f2] + 360);
                int32_t p2 = ix.price[f2];
                for (size_t j = 0; j < w3.size(); ++j) {
                    int32_t f3 = w3.at(j);
                    st.count++;
                    path.push_back(f3);
                    candidate c{p1 + p2 + ix.price[f3], ix.arr[f3] - dep1, path};
                    st.top.offer(std::move(c));
                    path.pop_back();
                }
            }
            path.pop_back();
            visited[mid2] = 0;
        }
    }
    path.pop_back();
    visited[mid1] = 0;
}

stats run_seq(const world& w, const query& q) {
    stats st;
    int32_t from_id = w.id_of(q.from), to_id = w.id_of(q.to);
    if (from_id < 0 || to_id < 0) return st;
    std::vector<uint8_t> visited(w.ix.n_airports, 0);
    std::vector<int32_t> path; path.reserve(3);
    visited[from_id] = 1;
    int32_t t1 = q.day * 1440, t2 = t1 + 1439;
    win w1 = window_of(w.ix, w.ix.by_from[from_id], t1, t2);
    for (size_t k = 0; k < w1.size(); ++k) {
        process_first(w.ix, to_id, visited, path, w1.at(k), st);
    }
    return st;
}

stats run_static(const world& w, const query& q, int threads) {
    int32_t from_id = w.id_of(q.from), to_id = w.id_of(q.to);
    if (from_id < 0 || to_id < 0) return {};
    int32_t t1 = q.day * 1440, t2 = t1 + 1439;
    win w1 = window_of(w.ix, w.ix.by_from[from_id], t1, t2);
    const size_t n = w1.size();
    std::vector<int32_t> firsts(n);
    for (size_t k = 0; k < n; ++k) firsts[k] = w1.at(k);
    std::vector<stats> parts(threads);
    std::vector<std::thread> ts;
    size_t per = (n + threads - 1) / std::max(1, threads);
    for (int t = 0; t < threads; ++t) {
        size_t lo = std::min(n, per * t), hi = std::min(n, per * (t + 1));
        if (lo >= hi) break;
        ts.emplace_back([&, t, lo, hi]() {
            std::vector<uint8_t> visited(w.ix.n_airports, 0);
            std::vector<int32_t> path; path.reserve(3);
            visited[from_id] = 1;
            for (size_t i = lo; i < hi; ++i) {
                parts[t].first_processed++;
                process_first(w.ix, to_id, visited, path, firsts[i], parts[t]);
            }
        });
    }
    for (auto& th : ts) th.join();
    stats st;
    for (auto& p : parts) { st.count += p.count; for (auto& c : p.top.heap) st.top.offer(c); }
    
    if (std::getenv("STAGE1_VERBOSE")) {
        std::fprintf(stderr, "[per-thread first_processed]");
        for (auto& p : parts) std::fprintf(stderr, " %lld", (long long)p.first_processed);
        std::fprintf(stderr, "\n");
    }

    return st;
}

stats run_dynamic(const world& w, const query& q, int threads, int chunk) {
    int32_t from_id = w.id_of(q.from), to_id = w.id_of(q.to);
    if (from_id < 0 || to_id < 0) return {};
    int32_t t1 = q.day * 1440, t2 = t1 + 1439;
    win w1 = window_of(w.ix, w.ix.by_from[from_id], t1, t2);
    const size_t n = w1.size();
    if (n == 0) return {};
    if (chunk < 1) chunk = 1;
    std::vector<int32_t> firsts(n);
    for (size_t k = 0; k < n; ++k) firsts[k] = w1.at(k);
    std::atomic<size_t> next{0};
    std::vector<stats> parts(threads);
    std::vector<std::thread> ts;
    for (int t = 0; t < threads; ++t) {
        ts.emplace_back([&, t]() {
            std::vector<uint8_t> visited(w.ix.n_airports, 0);
            std::vector<int32_t> path; path.reserve(3);
            visited[from_id] = 1;
            for (;;) {
                size_t lo = next.fetch_add((size_t)chunk);
                if (lo >= n) break;
                size_t hi = std::min(n, lo + (size_t)chunk);
                for (size_t i = lo; i < hi; ++i) {
                    parts[t].first_processed++;
                    process_first(w.ix, to_id, visited, path, firsts[i], parts[t]);
                }
            }
        });
    }
    for (auto& th : ts) th.join();
    stats st;
    for (auto& p : parts) { st.count += p.count; for (auto& c : p.top.heap) st.top.offer(c); }
    
    if (std::getenv("STAGE1_VERBOSE")) {
        std::fprintf(stderr, "[per-thread first_processed]");
        for (auto& p : parts) std::fprintf(stderr, " %lld", (long long)p.first_processed);
        std::fprintf(stderr, "\n");
    }
    
    return st;
}

std::vector<query> read_queries(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path);
    std::vector<query> qs;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        query q;
        if (!(ss >> q.from >> q.to >> q.day)) continue;
        q.id = "Q" + std::to_string(qs.size() + 1);
        qs.push_back(std::move(q));
    }
    return qs;
}

void print_result(const query& q, const stats& st, long ms) {
    std::printf("%s %s %s %d count=%lld ms=%ld\n",
                q.id.c_str(), q.from.c_str(), q.to.c_str(), q.day,
                (long long)st.count, ms);
    auto v = st.top.sorted();
    for (auto& c : v) {
        std::printf("  %lld %d", (long long)c.price, c.duration);
        for (size_t i = 0; i < c.flights.size(); ++i)
            std::printf("%s%d", i ? "-" : " ", c.flights[i]);
        std::printf("\n");
    }
    std::fflush(stdout);
}

}  // namespace

int main(int argc, char** argv) {
    std::string schedule_path = "../data/schedule.bin";
    std::string queries_path = "../data/queries.txt";
    std::string impl = "seq";
    int threads = 1, chunk = 16;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { if (++i < argc) return argv[i]; std::cerr << "missing " << a << "\n"; std::exit(2); };
        if (a == "--schedule") schedule_path = next();
        else if (a == "--queries") queries_path = next();
        else if (a == "--impl") impl = next();
        else if (a == "--threads") threads = std::stoi(next());
        else if (a == "--chunk") chunk = std::stoi(next());
        else { std::cerr << "unknown " << a << "\n"; return 2; }
    }
    try {
        auto t0 = std::chrono::steady_clock::now();
        auto s = schedule::open(schedule_path);
        world w = build_world(s);
        auto qs = read_queries(queries_path);
        auto t1 = std::chrono::steady_clock::now();
        std::fprintf(stderr, "[stage1] loaded %d flights, %d airports in %ld ms, impl=%s threads=%d chunk=%d\n",
                     s.n_flights, w.ix.n_airports,
                     (long)std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count(),
                     impl.c_str(), threads, chunk);

        for (auto& q : qs) {
            auto a = std::chrono::steady_clock::now();
            stats st;
            if (impl == "seq") st = run_seq(w, q);
            else if (impl == "static") st = run_static(w, q, threads);
            else if (impl == "dynamic") st = run_dynamic(w, q, threads, chunk);
            else { std::cerr << "unknown impl " << impl << "\n"; return 2; }
            auto b = std::chrono::steady_clock::now();
            long ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count();
            print_result(q, st, ms);
            std::fprintf(stderr, "[stage1] %s done in %ld ms\n", q.id.c_str(), ms);
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}