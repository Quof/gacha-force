// Makes the language packs (gamedata.hpp) from the two discs of the player, as tools/region/langpack.py.
#pragma once

#include "codebuild.hpp"

#include <string>

namespace gatcha {

// `one` and `other`: images of the USA and Japanese versions, in any order. Writes en.gfpack and
// ja.gfpack in `folder` (with a trailing separator). Same use of `progress` as build_code.
void make_language_packs(const std::string& one, const std::string& other, const std::string& folder, Progress& progress);

}  // namespace gatcha
