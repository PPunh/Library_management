#pragma once

#include <pqxx/pqxx>
#include <string>
#include <utility>

class Database {
public:
    explicit Database(std::string connection_string)
        : connection_string_(std::move(connection_string)) {}

    pqxx::connection connect() const {
        return pqxx::connection(connection_string_);
    }

private:
    std::string connection_string_;
};