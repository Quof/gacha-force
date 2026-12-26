// The translated code of the game, a library made on the player's computer from their disc (code-en,
// code-ja; runtime/module/gg4e08_module.h). Nothing of it is distributed: this makes it the first time,
// with DolRecomp and a small C compiler that come in the build folder next to the program.
#pragma once

#include "gg4e08_module.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>

namespace gatcha {

struct Progress {
  std::atomic<int> done{0}, total{1};
  std::atomic<bool> finished{false}, ok{false}, cancel{false};
  void fail(const std::string& why) {
    std::lock_guard lock(mutex_);
    if (error_.empty())
      error_ = why;
  }
  std::string error() {
    std::lock_guard lock(mutex_);
    return error_;
  }

private:
  std::mutex mutex_;
  std::string error_;
};

// The library for `dol`, or null if it is not there or was made for something else.
const GatchaCode* load_code(const std::string& base, const std::string& language, std::span<const uint8_t> dol);
// Makes it. Sets progress.finished at the end, and ok or an error. `base` ends with a separator.
void build_code(const std::string& base, const std::string& language, std::span<const uint8_t> dol, Progress& progress);

}  // namespace gatcha
