#pragma once

#include "crow.h"
#include "db/db_pool.hpp"
#include <string>

namespace auth {

struct SessionUser {
    bool authenticated = false;
    int id = 0;
    std::string username;
    std::string full_name;
    std::string role;
    std::string csrf_token;
};

std::string get_cookie(const crow::request& req, const std::string& name);
SessionUser current_user(const crow::request& req, Database& db);
bool valid_csrf(const crow::request& req, const SessionUser& user);
void bootstrap_admin(Database& db, const std::string& username,
                     const std::string& password, const std::string& email);
void migrate_schema(Database& db);
void register_routes(crow::SimpleApp& app, Database& db, bool secure_cookie);

} // namespace auth