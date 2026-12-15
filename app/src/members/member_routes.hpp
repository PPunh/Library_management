#pragma once

#include "crow.h"
#include "db/db_pool.hpp"

namespace members {
void register_routes(crow::SimpleApp& app, Database& db);
}