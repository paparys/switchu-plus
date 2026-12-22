#pragma once

#include <switch.h>

#include <functional>

// Queues Switube IPC commands for the single Switube service thread (the one
// that also fills the status cache). That thread owns the only IPC session and
// runs queued commands in order, so no Switube call ever runs on the menu's
// render thread and no two calls can overlap.
namespace switube_ipc {

// Result values raised by the service thread itself (not by the sysmodule).
inline constexpr Result kServiceMissing = static_cast<Result>(0x800000A1u);
inline constexpr Result kVersionMismatch = static_cast<Result>(0x800000A2u);

// Queue one command. Jobs run in order on the service thread. A job with
// `needsSession` opens the service session on that thread before it runs.
// `done` runs on the main thread from pump(), in the same order, with the
// job's result.
void submit(std::function<Result()> job,
            std::function<void(Result)> done = {},
            bool needsSession = true);

// Queue a command that has no result to report.
void submitVoid(std::function<void()> job, bool needsSession = true);

// Run the finished-callback queue on the main thread. Call once per frame.
void pump();

// Queue the service session close after the commands already queued.
void closeSession();

// True while a command is queued.
bool busy();

// Service thread only: run every queued job in order and queue its result
// callback for pump(). Never called on the menu's render thread.
void runQueuedJobs();

}  // namespace switube_ipc
