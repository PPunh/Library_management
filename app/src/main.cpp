#include "crow.h"
#include "config/config.hpp"
#include "db/db_pool.hpp"
#include "ui/layout.hpp"
#include "auth/auth_routes.hpp"
#include "books/book_routes.hpp"
#include "members/member_routes.hpp"
#include "loans/loans_routes.hpp"

#include <iostream>

int main() {
    try {
        AppConfig cfg = AppConfig::load();
        Database db(cfg.db_conn_string());
        auth::migrate_schema(db);
        auth::bootstrap_admin(db, cfg.admin_username, cfg.admin_password, cfg.admin_email);

        crow::SimpleApp app;
        const bool secure_cookie = cfg.cookie_secure == "true" || cfg.cookie_secure == "1";
        auth::register_routes(app, db, secure_cookie);
        books::register_routes(app, db);
        members::register_routes(app, db);
        loans::register_routes(app, db);

        CROW_ROUTE(app, "/")([&db](const crow::request& req, crow::response& res) {
            const auth::SessionUser user = auth::current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }

            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result stats = txn.exec(
                    "SELECT (SELECT COUNT(*) FROM books) AS book_count, "
                    "(SELECT COALESCE(SUM(quantity - borrowed_count), 0) FROM books) AS available_count, "
                    "(SELECT COUNT(*) FROM members) AS member_count, "
                    "(SELECT COUNT(*) FROM borrow_records WHERE returned = FALSE AND due_date < CURRENT_DATE) "
                    "AS overdue_count");
                const auto& row = stats[0];
                const std::string body = user.role == "member"
                    ? "<section class=\"dashboard-card\"><p class=\"eyebrow\">MEMBER</p><h1>Welcome, " +
                      ui::escape_html(user.full_name) +
                      "</h1><p class=\"page-lede\">Browse books, read available digital editions, and request a physical copy.</p>"
                      "<p class=\"quick-actions\"><a class=\"w3-button w3-teal w3-round\" href=\"/books\">Browse catalog</a> "
                      "<a class=\"w3-button w3-light-grey w3-round\" href=\"/loans\">My requests</a></p></section>"
                    : ui::render_template("templates/dashboard.html", {
                        {"full_name", ui::escape_html(user.full_name)},
                        {"role", ui::escape_html(user.role)},
                        {"book_count", row["book_count"].as<std::string>()},
                        {"available_count", row["available_count"].as<std::string>()},
                        {"member_count", row["member_count"].as<std::string>()},
                        {"overdue_count", row["overdue_count"].as<std::string>()}
                    });
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Dashboard", body, user.username,
                                                        user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Dashboard request failed: " << error.what() << '\n';
                res.code = 500;
                res.write("Unable to load the dashboard.");
                res.end();
            }
        });

        CROW_ROUTE(app, "/static/<string>")([](const std::string& filename) {
            if (filename != "w3.css" && filename != "library.css") return crow::response(404);
            crow::response response(ui::load_file("static/" + filename));
            response.set_header("Content-Type", "text/css; charset=utf-8");
            return response;
        });

        std::cout << "Library app listening on port " << cfg.app_port << '\n';
        app.port(static_cast<uint16_t>(cfg.app_port)).multithreaded().run();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Application startup failed: " << error.what() << '\n';
        return 1;
    }
}