#include <atomic>
#include <chrono>
#include <memory>
#include <unordered_map>

#include <boost/asio.hpp>
#include <boost/asio/experimental/awaitable_operators.hpp>

#include "aggregator.hpp"

namespace {

using namespace lab3;
namespace asio = boost::asio;
using asio::awaitable;
using asio::co_spawn;
using asio::detached;
using asio::use_awaitable;
using namespace asio::experimental::awaitable_operators;
using clock = std::chrono::steady_clock;
using timer = asio::steady_timer;
using search_t = lab3::search;

struct search_state {
    std::shared_ptr<const search_t> s;
    std::function<void(answer)> done;
    std::unordered_map<price_key, std::vector<std::pair<int,int>>> key_users;
    std::mutex mu;
    std::unordered_map<price_key, price_result> ok_answers;
    std::atomic<int> pending{0};
    std::atomic<bool> finished{false};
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
    auto r = build_results(*st);
    st->done(answer::of(*st->s, std::move(r)));
}

class coro_aggregator : public aggregator {
public:
    explicit coro_aggregator(kit& k)
        : kit_(k), client_(k.client), io_(1), work_(asio::make_work_guard(io_)) {
        io_thread_ = std::thread([this] { io_.run(); });
    }
    ~coro_aggregator() override {
        work_.reset();
        io_.stop();
        if (io_thread_.joinable()) io_thread_.join();
    }

    void search(std::shared_ptr<const search_t> s, std::function<void(answer)> done) override {
        auto st = std::make_shared<search_state>();
        st->s = s;
        st->done = std::move(done);

        for (std::size_t ri = 0; ri < s->routes.size(); ++ri) {
            auto& fl = s->routes[ri].flights;
            for (std::size_t fi = 0; fi < fl.size(); ++fi)
                st->key_users[fl[fi].key()].push_back({(int)ri, (int)fi});
        }
        st->pending.store((int)st->key_users.size());

        for (auto& [key, users] : st->key_users) {
            co_spawn(io_, run_key(st, key), detached);
        }
        co_spawn(io_, run_deadline(st), detached);
    }

private:
    awaitable<void> run_key(std::shared_ptr<search_state> st, price_key key) {
        auto deadline = st->s->deadline - std::chrono::milliseconds(3);

        while (slots_[key.airline] >= kit_.limit(key.airline)) {
            timer t(io_);
            t.expires_at(std::min(deadline, clock::now() + std::chrono::milliseconds(2)));
            co_await t.async_wait(use_awaitable);
            if (clock::now() >= deadline) {
                if (--st->pending == 0) finish(st);
                co_return;
            }
        }
        ++slots_[key.airline];

        timer dl(io_);
        dl.expires_at(deadline);
        auto res = co_await (client_.async_get(key, st->s->id)
                             || dl.async_wait(use_awaitable));
        --slots_[key.airline];

        if (res.index() == 0) {
            price_result pr = std::move(std::get<0>(res));
            if (pr.ok()) {
                std::lock_guard lk(st->mu);
                st->ok_answers[key] = std::move(pr);
            }
        }
        if (--st->pending == 0) finish(st);
    }

    awaitable<void> run_deadline(std::shared_ptr<search_state> st) {
        timer t(io_);
        t.expires_at(st->s->deadline - std::chrono::milliseconds(2));
        co_await t.async_wait(use_awaitable);
        finish(st);
    }

    kit& kit_;
    airline_client& client_;
    asio::io_context io_;
    asio::executor_work_guard<asio::io_context::executor_type> work_;
    std::thread io_thread_;
    std::unordered_map<std::string, int> slots_;
};

LAB3_REGISTER("coro", coro_aggregator);

}  // namespace