// Communication protocol between the parent and worker processes.
//
// stdin (parent -> worker)
//     The parent sends a length-prefixed binary PageTask using encode_task().
//     The worker reads it using read_task(). Only one task may be outstanding
//     per worker at any time.
//
// stdout (worker -> parent)
//     Upon successfully completing a task, the worker writes task_done
//     followed by a newline and flushes stdout. The parent can then assign
//     another task to the worker. stdout is reserved for protocol messages.
//
// stderr (worker -> parent)
//     The worker writes human-readable, newline-delimited log messages.
//
// Shutdown
//     The parent closes the worker's stdin when there are no more tasks.
//     The worker exits upon reaching EOF.
//
// Failure
//     If the worker exits unexpectedly, the parent considers its outstanding
//     task failed and starts a replacement worker if more tasks remain

#pragma once

#include "task.hpp"
#include <istream>
#include <optional>
#include <string>
#include <string_view>

namespace worker_protocol {
inline constexpr std::string_view TASK_DONE = "done";

using EncodedBytes = std::string;

EncodedBytes encode_task(const PageTask &task);
std::optional<PageTask> read_task(std::istream &in);
} // namespace worker_protocol
