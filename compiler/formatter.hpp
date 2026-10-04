// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#pragma once

#include "parser.hpp"
#include "source.hpp"

#include <string>

namespace l001 {

// Requires an error-free CST. The returned text is re-lexed by the driver
// before any file is written.
std::string format_cst(const SourceSnapshot& source, const Cst& syntax);

} // namespace l001
