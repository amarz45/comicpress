// What the fake worker and the tests that use it have to agree on.

#pragma once

namespace fake_worker {
// The fake worker exits with a failure when it's given an archive entry with
// this name.
inline constexpr auto CRASH_PAGE = "crash.png";

// The fake worker gives every page it writes this extension, regardless of the
// input page's extension.
inline constexpr auto OUTPUT_EXTENSION = ".png";
} // namespace fake_worker
