#pragma once

#include <cstdlib>
#include <stdexcept>
#include <string>

struct AppConfig {
    int app_port = 8080;
    std::string db_host;
    std::string db_port;
    std::string db_name;
    std::string db_user;
    std::string db_password;
    std::string admin_username;
    std::string admin_password;
    std::string admin_email;
    std::string cookie_secure;

    static std::string env(const char* name, const std::string& fallback = "") {
        const char* value = std::getenv(name);
        return value ? value : fallback;
    }

    static AppConfig load() {
        AppConfig config;
        const std::string port = env("APP_PORT", "8080");
        try {
            size_t parsed = 0;
            const long value = std::stol(port, &parsed);
            if (parsed != port.size() || value < 1 || value > 65535) {
                throw std::invalid_argument("port out of range");
            }
            config.app_port = static_cast<int>(value);
        } catch (const std::exception&) {
            throw std::runtime_error("APP_PORT must be a number between 1 and 65535");
        }

        config.db_host = env("DB_HOST", "localhost");
        config.db_port = env("DB_PORT", "5432");
        config.db_name = env("DB_NAME");
        config.db_user = env("DB_USER");
        config.db_password = env("DB_PASSWORD");
        config.admin_username = env("ADMIN_USERNAME");
        config.admin_password = env("ADMIN_PASSWORD");
        config.admin_email = env("ADMIN_EMAIL", "admin@localhost");
        config.cookie_secure = env("COOKIE_SECURE", "false");

        if (config.db_name.empty() || config.db_user.empty()) {
            throw std::runtime_error("DB_NAME and DB_USER must be configured");
        }
        return config;
    }

    std::string db_conn_string() const {
        const auto quote = [](const std::string& value) {
            std::string result = "'";
            for (char ch : value) {
                if (ch == '\\' || ch == '\'') result += '\\';
                result += ch;
            }
            result += '\'';
            return result;
        };
        return "host=" + quote(db_host) + " port=" + quote(db_port) +
               " dbname=" + quote(db_name) + " user=" + quote(db_user) +
               " password=" + quote(db_password);
    }
};