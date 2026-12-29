// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.
#pragma once

#include "parser.hpp"
#include "semantic.hpp"

namespace l001 {

void check_program(const Cst& cst, SemanticModel& semantic, bool library = false, bool c_lib = false, bool test_mode = false);

} // namespace l001
