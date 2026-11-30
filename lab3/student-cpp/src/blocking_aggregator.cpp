#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <vector>

#include "aggregator.hpp"

namespace {

using namespace lab3;
using clock = std::chrono::steady_clock;
using search_t = lab3::search;

struct search_state {
    std::shared_ptr<const search_t> s;
    std::function<void(answer)> done;

    std::unordered_map<price_key, std::vector<std::pair<int,int>>> key_users;

    std::mutex mu;
    std::unordered_map<price_key, price_result> ok_answers;
    std::atomic<int> pending{0};
    std::atomic<bool> finished{false};
    std::stop_source stop;

    std::mutex pending_mu;
    std::condition_variable pending_cv;
};

std::vector<answer::route_result> build_results(search_state& st) {
    std::vector<answer::route_result> out(st.s->routes.size());
    std::lock_guard lk(st.mu);
    for (std::size_t ri = 0; ri < st.s->routes.size(); ++ri) {
        bool any_no_seats = false, all_ok = true;
        int32_t sum = 0;
        for (auto& f : st.s->routes[ri].flights) {
            auto it = st.ok_answers.find(f.key());
            if (it == st.ok_answers.end()) { all_ok = false; continue; }
            int32_t p = it->second.price_of(f.id);
            if (p < 0) { any_no_seats = true; break; }
            sum += p;
        }
        if (any_no_seats) out[ri] = answer::route_result::no_seats();
        else if (all_ok)   out[ri] = answer::route_result::priced(sum);
        else               out[ri] = answer::route_result::unpriced();
    }
    return out;
}

void finish(std::shared_ptr<search_state> st) {
    if (st->finished.exchange(true)) return;
    st->stop.request_stop();
    {
        std::unique_lock lk(st->pending_mu);
        st->pending_cv.wait_for(lk, std::chrono::milliseconds(20), [&] {
            return st->pending.load() == 0;
        });
    }
    auto results = build_results(*st);
    st->done(answer::of(*st->s, std::move(results)));
}

class pool {
public:
    explicit pool(int n) {
        for (int i = 0; i < n; ++i) threads_.emplace_back([this] { worker(); });
    }
    ~pool() {
        {
            std::lock_guard lk(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        for (auto& t : threads_) t.join();
    }
    void submit(std::function<void()> job) {
        {
            std::lock_guard lk(mu_);
            jobs_.push_back(std::move(job));
        }
        cv_.notify_one();
    }
private:
    void worker() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock lk(mu_);
                cv_.wait(lk, [&] { return stop_ || !jobs_.empty(); });
                if (stop_ && jobs_.empty()) return;
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
            job();
        }
    }
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> jobs_;
    std::vector<std::thread> threads_;
    bool stop_ = false;
};

class blocking_aggregator : public aggregator {
public:
    explicit blocking_aggregator(kit& k)
        : kit_(k),
          client_(k.client),
          pool_(k.int_option("pool", 200)) {}

    void search(std::shared_ptr<const search_t> s, std::function<void(answer)> done) override {
        auto st = std::make_shared<search_state>();
        st->s = s;
        st->done = std::move(done);

        for (std::size_t ri = 0; ri < s->routes.size(); ++ri) {
            const auto& fl = s->routes[ri].flights;
            for (std::size_t fi = 0; fi < fl.size(); ++fi) {
                st->key_users[fl[fi].key()].push_back({(int)ri, (int)fi});
            }
        }
        st->pending.store((int)st->key_users.size());

        for (auto& [key, users] : st->key_users) {
            auto self = st;
            pool_.submit([this, self, key = key] { run_key(self, key); });
        }

        auto wd = st;
        std::thread([wd] {
            auto deadline = wd->s->deadline;
            auto eps = std::chrono::milliseconds(5);
            std::this_thread::sleep_until(deadline - eps);
            finish(wd);
        }).detach();
    }

private:
    void run_key(std::shared_ptr<search_state> st, price_key key) {
        auto airline = key.airline;
        int limit = kit_.limit(airline);
        if (limit > 1) --limit;

        {
            std::unique_lock lk(slot_mu_);
            auto deadline = st->s->deadline - std::chrono::milliseconds(3);
            bool acquired = slot_cv_.wait_until(lk, deadline, [&] {
                return st->stop.stop_requested() || slots_[airline] < limit;
            });
            if (!acquired || st->stop.stop_requested()) {
                if (st->pending.fetch_sub(1) == 1) {
                    std::lock_guard plk(st->pending_mu);
                    st->pending_cv.notify_all();
                }
                return;
            }
            ++slots_[airline];
        }

        auto now = clock::now();
        auto remaining = st->s->deadline - now;
        auto eps = std::chrono::milliseconds(3);
        auto timeout = std::max(std::chrono::nanoseconds::zero(), remaining - eps);

        price_result res;
        if (timeout.count() > 0 && !st->stop.stop_requested()) {
            res = client_.get(key, st->s->id, timeout, st->stop.get_token());
        } else {
            res.k = price_result::kind::timeout;
        }

        {
            std::lock_guard lk(slot_mu_);
            --slots_[airline];
        }
        slot_cv_.notify_one();

        if (res.ok()) {
            std::lock_guard lk(st->mu);
            st->ok_answers[key] = std::move(res);
        } else if (res.k == price_result::kind::err) {
            auto left = st->s->deadline - clock::now();
            if (left > std::chrono::milliseconds(50) && !st->stop.stop_requested()) {
                auto t2 = std::min<std::chrono::nanoseconds>(left - std::chrono::milliseconds(3),
                                                              std::chrono::milliseconds(100));
                auto r2 = client_.get(key, st->s->id, t2, st->stop.get_token());
                if (r2.ok()) {
                    std::lock_guard lk(st->mu);
                    st->ok_answers[key] = std::move(r2);
                }
            }
        }

        if (st->pending.fetch_sub(1) == 1) {
            std::lock_guard plk(st->pending_mu);
            st->pending_cv.notify_all();
        }
    }

    kit& kit_;
    airline_client& client_;
    pool pool_;
    std::mutex slot_mu_;
    std::condition_variable slot_cv_;
    std::unordered_map<std::string, int> slots_;
};

LAB3_REGISTER("blocking", blocking_aggregator);

}  // namespace