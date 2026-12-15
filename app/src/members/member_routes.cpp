#include "members/member_routes.hpp"

#include "auth/auth_routes.hpp"
#include "ui/layout.hpp"

#include <algorithm>
#include <cctype>
#include <iostream>

namespace members {
namespace {

bool authorize(const crow::request& req, crow::response& res, Database& db,
               auth::SessionUser& user, bool post = false) {
    user = auth::current_user(req, db);
    if (!user.authenticated) {
        res.redirect("/login");
        res.end();
        return false;
    }
    if (user.role != "superuser") {
        res.code = 403;
        res.write("Forbidden");
        res.end();
        return false;
    }
    if (post && !auth::valid_csrf(req, user)) {
        res.code = 403;
        res.write("Invalid request. Reload the page and try again.");
        res.end();
        return false;
    }
    return true;
}

std::string value(const crow::query_string& params, const char* key) {
    const char* item = params.get(key);
    return item ? item : "";
}

std::string form_value(const crow::request& req, const char* key) {
    const auto params = req.get_body_params();
    return value(params, key);
}

void render_error(crow::response& res, const auth::SessionUser& user,
                  const std::string& message, int status = 400) {
    const std::string body = "<div class=\"w3-panel w3-pale-red w3-leftbar w3-border-red\">" +
        ui::escape_html(message) + "</div><p><a href=\"/members\">Back to members</a></p>";
    res.code = status;
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_authenticated_page("Error", body, user.username, user.csrf_token, user.role));
    res.end();
}

std::string member_form(bool editing, const std::string& id = "",
                        const std::string& name = "", const std::string& type = "",
                        const std::string& phone = "") {
    const std::string action = editing ? "/members/" + ui::escape_html(id) + "/edit" : "/members";
    return "<div class=\"w3-card w3-white w3-round w3-padding\"><h3>" +
        std::string(editing ? "Edit member" : "Add member") + "</h3>"
        "<form method=\"POST\" action=\"" + action + "\" class=\"standalone-form\">"
        "<input type=\"hidden\" name=\"csrf_token\" value=\"{{csrf_token}}\">"
        "<p><label>Full name</label><input class=\"w3-input w3-border\" name=\"name\" maxlength=\"255\" required value=\"" +
        ui::escape_html(name) + "\"></p>"
        "<p><label>Member type</label><input class=\"w3-input w3-border\" name=\"member_type\" maxlength=\"100\" required value=\"" +
        ui::escape_html(type) + "\"></p>"
        "<p><label>Phone</label><input class=\"w3-input w3-border\" name=\"phone\" maxlength=\"50\" required value=\"" +
        ui::escape_html(phone) + "\"></p>"
        "<button class=\"w3-button w3-teal w3-round\" type=\"submit\">Save</button> "
        "<a class=\"w3-button w3-light-grey w3-round\" href=\"/members\">Cancel</a></form></div>";
}

bool valid_member(const std::string& name, const std::string& type, const std::string& phone) {
    return !name.empty() && name.size() <= 255 &&
           !type.empty() && type.size() <= 100 && !phone.empty() && phone.size() <= 50;
}

} // namespace

void register_routes(crow::SimpleApp& app, Database& db) {
    CROW_ROUTE(app, "/members").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            try {
                const std::string search = value(req.url_params, "q");
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result result = txn.exec_params(
                    "SELECT member_id, name, member_type, phone FROM members "
                    "WHERE ($1 = '' OR name ILIKE '%' || $1 || '%' OR member_id ILIKE '%' || $1 || '%') "
                    "ORDER BY name, member_id", search);
                txn.commit();

                std::string rows;
                for (const auto& row : result) {
                    const std::string id = row["member_id"].as<std::string>();
                    rows += "<tr><td data-label=\"Member ID\">" + ui::escape_html(id) + "</td><td data-label=\"Full name\">" +
                        ui::escape_html(row["name"].as<std::string>()) + "</td><td data-label=\"Type\">" +
                        ui::escape_html(row["member_type"].as<std::string>()) + "</td><td data-label=\"Phone\">" +
                        ui::escape_html(row["phone"].as<std::string>()) + "</td><td data-label=\"Actions\">"
                        "<a class=\"w3-button w3-small w3-blue w3-round\" href=\"/members/" +
                        ui::escape_html(id) + "/edit\">Edit</a> "
                        "<a class=\"w3-button w3-small w3-red w3-round\" href=\"/members/" +
                        ui::escape_html(id) + "/delete\">Delete</a></td></tr>";
                }
                if (rows.empty()) rows = "<tr><td colspan=\"5\" class=\"w3-center\">No members found.</td></tr>";
                std::string notice;
                const std::string status = value(req.url_params, "status");
                if (status == "created") {
                    notice = "Member added.";
                    const std::string generated_id = value(req.url_params, "id");
                    if (!generated_id.empty()) notice += " Generated ID: " + ui::escape_html(generated_id);
                }
                else if (status == "updated") notice = "Member updated.";
                else if (status == "deleted") notice = "Member deleted.";
                const std::string notice_html = notice.empty() ? "" :
                    "<div class=\"w3-panel w3-pale-green\">" + notice + "</div>";

                const std::string body =
                    "<div class=\"w3-card w3-white w3-round w3-padding\"><h3>Manage members</h3>" + notice_html +
                    "<p><a class=\"w3-button w3-teal w3-round\" href=\"/members/new\">+ Add member</a></p>"
                    "<form method=\"GET\" action=\"/members\" class=\"w3-row-padding w3-margin-bottom\">"
                    "<div class=\"w3-threequarter\"><input class=\"w3-input w3-border\" name=\"q\" placeholder=\"Search name or member ID\" value=\"" +
                    ui::escape_html(search) + "\"></div><div class=\"w3-quarter\">"
                    "<button class=\"w3-button w3-blue w3-round\" type=\"submit\">Search</button></div></form>"
                    "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                    "<th>Member ID</th><th>Full name</th><th>Type</th><th>Phone</th><th>Actions</th>"
                    "</tr></thead><tbody>" + rows + "</tbody></table></div></div>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Members", body, user.username, user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Members page failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load members.", 500);
            }
        });

    CROW_ROUTE(app, "/members/new").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            res.set_header("Content-Type", "text/html; charset=utf-8");
            res.write(ui::render_authenticated_page("Add member", member_form(false),
                                                      user.username, user.csrf_token, user.role));
            res.end();
        });

    CROW_ROUTE(app, "/members").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            const std::string name = form_value(req, "name");
            const std::string type = form_value(req, "member_type");
            const std::string phone = form_value(req, "phone");
            if (!valid_member(name, type, phone)) {
                render_error(res, user, "Please complete all member fields within the allowed limits.");
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result inserted = txn.exec_params(
                    "INSERT INTO members (name, member_type, phone) VALUES ($1, $2, $3) RETURNING member_id",
                    name, type, phone);
                const std::string generated_id = inserted[0]["member_id"].as<std::string>();
                txn.commit();
                res.redirect("/members?status=created&id=" + generated_id);
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Create member failed: " << error.what() << '\n';
                render_error(res, user, "Unable to add member. Please try again.");
            }
        });

    CROW_ROUTE(app, "/members/<string>/edit").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = txn.exec_params(
                    "SELECT name, member_type, phone FROM members WHERE member_id = $1", id);
                if (result.empty()) {
                    render_error(res, user, "Member not found.", 404);
                    return;
                }
                const auto& row = result[0];
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Edit member",
                    member_form(true, id, row["name"].as<std::string>(),
                                row["member_type"].as<std::string>(), row["phone"].as<std::string>()),
                    user.username, user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Edit member page failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load member.", 500);
            }
        });

    CROW_ROUTE(app, "/members/<string>/edit").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            const std::string name = form_value(req, "name");
            const std::string type = form_value(req, "member_type");
            const std::string phone = form_value(req, "phone");
            if (!valid_member(name, type, phone)) {
                render_error(res, user, "Please complete all member fields within the allowed limits.");
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result result = txn.exec_params(
                    "UPDATE members SET name = $1, member_type = $2, phone = $3 WHERE member_id = $4",
                    name, type, phone, id);
                if (result.affected_rows() == 0) {
                    txn.abort();
                    render_error(res, user, "Member not found.", 404);
                    return;
                }
                txn.commit();
                res.redirect("/members?status=updated");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Update member failed: " << error.what() << '\n';
                render_error(res, user, "Unable to update member.");
            }
        });

    CROW_ROUTE(app, "/members/<string>/delete").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = txn.exec_params(
                    "SELECT name FROM members WHERE member_id = $1", id);
                if (result.empty()) {
                    render_error(res, user, "Member not found.", 404);
                    return;
                }
                const std::string body =
                    "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Delete member</h1>"
                    "<p>Are you sure you want to delete <strong>" +
                    ui::escape_html(result[0]["name"].as<std::string>()) +
                    "</strong>? This action cannot be undone.</p>"
                    "<form method=\"POST\" action=\"/members/" + ui::escape_html(id) +
                    "/delete\" class=\"standalone-form\"><input type=\"hidden\" name=\"csrf_token\" "
                    "value=\"{{csrf_token}}\"><button class=\"w3-button w3-red w3-round\" "
                    "type=\"submit\">Delete member</button> "
                    "<a class=\"w3-button w3-light-grey w3-round\" href=\"/members\">Cancel</a></form></div>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Delete member", body, user.username,
                                                         user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Delete member confirmation failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load the delete confirmation.", 500);
            }
        });

    CROW_ROUTE(app, "/members/<string>/delete").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result result = txn.exec_params("DELETE FROM members WHERE member_id = $1", id);
                if (result.affected_rows() == 0) {
                    txn.abort();
                    render_error(res, user, "Member not found.", 404);
                    return;
                }
                txn.commit();
                res.redirect("/members?status=deleted");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Delete member failed: " << error.what() << '\n';
                render_error(res, user, "Unable to delete member. Check whether loan history refers to them.");
            }
        });
}

} // namespace members
