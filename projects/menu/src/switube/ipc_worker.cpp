#include "switube/ipc_worker.hpp"

#include "switube/ipc_client.h"
#include "switube/status_cache.hpp"

#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

namespace switube_ipc {
namespace {

struct Job {
    std::function<Result()> run;
    std::function<void(Result)> done;
    bool needsSession = true;
};

struct State {
    std::mutex mu;
    std::deque<Job> jobs;
    std::vector<std::function<void()>> done;
};

// Leaked on purpose: the service thread may still be alive during exit.
State& state() {
    static State* s = new State();
    return *s;
}

} // namespace

void submit(std::function<Result()> job, std::function<void(Result)> done,
            bool needsSession) {
    if (!job)
        return;
    State& s = state();
    {
        std::lock_guard<std::mutex> lock(s.mu);
        Job entry;
        entry.run = std::move(job);
        entry.done = std::move(done);
        entry.needsSession = needsSession;
        s.jobs.push_back(std::move(entry));
    }
    // The service thread owns the only Switube session. Start it if needed
    // and wake it so this command runs at once.
    switube_status::ensureRunning(true);
}

void submitVoid(std::function<void()> job, bool needsSession) {
    if (!job)
        return;
    submit([fn = std::move(job)]() -> Result {
        fn();
        return 0;
    }, {}, needsSession);
}

void runQueuedJobs() {
    State& s = state();
    for (;;) {
        Job job;
        {
            std::lock_guard<std::mutex> lock(s.mu);
            if (s.jobs.empty())
                return;
            job = std::move(s.jobs.front());
            s.jobs.pop_front();
        }

        Result rc = 0;
        if (job.needsSession) {
            if (!switubeIpcIsRegistered()) {
                rc = kServiceMissing;
            } else {
                rc = switubeIpcInitialize();
                if (R_SUCCEEDED(rc))
                    rc = job.run();
            }
        } else {
            rc = job.run();
        }

        if (job.done) {
            std::lock_guard<std::mutex> lock(s.mu);
            s.done.push_back([done = std::move(job.done), rc]() { done(rc); });
        }
    }
}

void pump() {
    State& s = state();
    std::vector<std::function<void()>> ready;
    {
        std::lock_guard<std::mutex> lock(s.mu);
        if (s.done.empty())
            return;
        ready.swap(s.done);
    }
    for (auto& fn : ready)
        fn();
}

void closeSession() {
    submitVoid([]() { switubeIpcExit(); }, false);
}

bool busy() {
    State& s = state();
    std::lock_guard<std::mutex> lock(s.mu);
    return !s.jobs.empty();
}

} // namespace switube_ipc
