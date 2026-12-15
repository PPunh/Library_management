#include "loans/loans_routes.hpp"

#include "auth/auth_routes.hpp"
#include "ui/layout.hpp"

#include <openssl/rand.h>

#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace loans {
namespace {

bool authorize(const crow::request& req, crow::response& res, Database& db,
               auth::SessionUser& user, bool post = false) {
    user = auth::current_user(req, db);
    if (!user.authenticated) {
        res.redirect("/login");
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
        ui::escape_html(message) + "</div><p><a href=\"/loans\">Back to loans</a></p>";
    res.code = status;
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_authenticated_page("Error", body, user.username, user.csrf_token, user.role));
    res.end();
}

void render_confirmation(crow::response& res, const auth::SessionUser& user,
                        const std::string& title, const std::string& message,
                        const std::string& action, const std::string& submit_label,
                        const std::string& button_class = "w3-teal") {
    const std::string body =
        "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>" + ui::escape_html(title) +
        "</h1><p>" + message + "</p><form method=\"POST\" action=\"" +
        ui::escape_html(action) + "\" class=\"standalone-form\">"
        "<input type=\"hidden\" name=\"csrf_token\" value=\"{{csrf_token}}\">"
        "<button class=\"w3-button " + button_class +
        " w3-round\" type=\"submit\">" + ui::escape_html(submit_label) + "</button> "
        "<a class=\"w3-button w3-light-grey w3-round\" href=\"/loans\">Cancel</a></form></div>";
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_authenticated_page(title, body, user.username,
                                             user.csrf_token, user.role));
    res.end();
}

bool require_superuser(crow::response& res, const auth::SessionUser& user) {
    if (user.role == "superuser") return true;
    res.code = 403;
    res.write("Forbidden");
    res.end();
    return false;
}

bool valid_date(const std::string& date) {
    if (date.size() != 10 || date[4] != '-' || date[7] != '-') return false;
    for (size_t i = 0; i < date.size(); ++i) {
        if (i != 4 && i != 7 && (date[i] < '0' || date[i] > '9')) return false;
    }
    return true;
}

std::string new_borrow_id() {
    unsigned char bytes[12];
    if (RAND_bytes(bytes, sizeof(bytes)) != 1) {
        throw std::runtime_error("Secure random generator failed");
    }
    std::ostringstream result;
    result << "LN-" << std::hex << std::setfill('0');
    for (unsigned char byte : bytes) result << std::setw(2) << static_cast<int>(byte);
    return result.str();
}

std::string new_request_id() {
    const std::string borrow_id = new_borrow_id();
    return "RQ-" + borrow_id.substr(3);
}

} // namespace

void register_routes(crow::SimpleApp& app, Database& db) {
    CROW_ROUTE(app, "/loans").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (user.role == "member") {
                try {
                    auto conn = db.connect();
                    pqxx::nontransaction txn(conn);
                    const pqxx::result requests = txn.exec_params(
                        "SELECT lr.request_id, b.book_id, b.title, lr.request_date::date::text AS requested_on, "
                        "lr.status, br.due_date::text AS due_date "
                        "FROM loan_requests lr JOIN books b ON b.book_id = lr.book_id "
                        "LEFT JOIN borrow_records br ON br.borrow_id = lr.borrow_id "
                        "WHERE lr.user_id = $1 ORDER BY lr.request_date DESC",
                        user.id);
                    std::string rows;
                    for (const auto& row : requests) {
                        const std::string due = row["due_date"].is_null()
                            ? "-" : row["due_date"].as<std::string>();
                        const std::string book_id = ui::escape_html(row["book_id"].as<std::string>());
                        rows += "<tr><td data-label=\"Book\">" + ui::escape_html(row["title"].as<std::string>()) +
                            "</td><td data-label=\"Requested\">" + row["requested_on"].as<std::string>() +
                            "</td><td data-label=\"Status\">" + ui::escape_html(row["status"].as<std::string>()) +
                            "</td><td data-label=\"Due date\">" + due +
                            "</td><td data-label=\"Details\"><a class=\"w3-button w3-small w3-light-grey w3-round\" "
                            "href=\"/books/detail/" + book_id + "\">Book details</a></td></tr>";
                    }
                    if (rows.empty()) rows = "<tr><td colspan=\"5\" class=\"w3-center\">No loan requests yet.</td></tr>";
                    const std::string status = value(req.url_params, "status");
                    const std::string notice = status == "requested"
                        ? "<div class=\"w3-panel w3-pale-green\">Your request was submitted for approval.</div>"
                        : "";
                    const std::string body =
                        "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>My loan requests</h1>"
                        + notice +
                        "<p>Choose a book in the catalog to request a physical copy. A superuser must approve it.</p>"
                        "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                        "<th>Book</th><th>Requested</th><th>Status</th><th>Due date</th><th>Details</th>"
                        "</tr></thead><tbody>" + rows + "</tbody></table></div>"
                        "<p><a class=\"w3-button w3-teal w3-round\" href=\"/books\">Browse catalog</a></p></div>";
                    res.set_header("Content-Type", "text/html; charset=utf-8");
                    res.write(ui::render_authenticated_page("My loan requests", body, user.username,
                                                              user.csrf_token, user.role));
                    res.end();
                } catch (const std::exception& error) {
                    std::cerr << "Member loan requests page failed: " << error.what() << '\n';
                    render_error(res, user, "Unable to load your loan requests.", 500);
                }
                return;
            }
            if (!require_superuser(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result loan_result = txn.exec(
                    "SELECT br.borrow_id, b.title, m.name, br.borrow_date::text, br.due_date::text, "
                    "br.returned, br.return_date::text, br.fine::BIGINT AS fine, "
                    "(NOT br.returned AND br.due_date < CURRENT_DATE) AS overdue "
                    "FROM borrow_records br JOIN books b ON b.book_id = br.book_id "
                    "JOIN members m ON m.member_id = br.member_id "
                    "ORDER BY br.returned, br.due_date, br.borrow_date DESC");
                const pqxx::result request_result = txn.exec(
                    "SELECT lr.request_id, b.title, m.name, u.username, lr.request_date::date::text AS requested_on "
                    "FROM loan_requests lr JOIN books b ON b.book_id = lr.book_id "
                    "JOIN members m ON m.member_id = lr.member_id JOIN users u ON u.id = lr.user_id "
                    "WHERE lr.status = 'pending' ORDER BY lr.request_date");
                txn.commit();

                std::string rows;
                for (const auto& row : loan_result) {
                    const bool returned = row["returned"].as<bool>();
                    const bool overdue = row["overdue"].as<bool>();
                    rows += "<tr><td data-label=\"Loan ID\">" + ui::escape_html(row["borrow_id"].as<std::string>()) +
                        "</td><td data-label=\"Book\">" + ui::escape_html(row["title"].as<std::string>()) +
                        "</td><td data-label=\"Member\">" + ui::escape_html(row["name"].as<std::string>()) +
                        "</td><td data-label=\"Checked out\">" + row["borrow_date"].as<std::string>() +
                        "</td><td data-label=\"Due date\">" + row["due_date"].as<std::string>() +
                        "</td><td data-label=\"Status\">" + (returned ? "Returned (" + row["return_date"].as<std::string>() + ")" :
                            overdue ? "<span class=\"w3-text-red\">Overdue</span>" : "On loan") +
                        "</td><td data-label=\"Fine\">LAK " +
                        ui::intcomma(row["fine"].as<long long>()) + "</td><td data-label=\"Actions\">";
                    if (!returned) {
                        rows += "<a class=\"w3-button w3-small w3-teal w3-round\" href=\"/loans/" +
                            ui::escape_html(row["borrow_id"].as<std::string>()) + "/return\">Return</a>";
                    } else {
                        rows += "-";
                    }
                    rows += "</td></tr>";
                }
                if (rows.empty()) rows = "<tr><td colspan=\"8\" class=\"w3-center\">No loan records yet.</td></tr>";
                std::string request_rows;
                for (const auto& row : request_result) {
                    const std::string request_id = row["request_id"].as<std::string>();
                    request_rows += "<tr><td data-label=\"Book\">" + ui::escape_html(row["title"].as<std::string>()) +
                        "</td><td data-label=\"Member\">" + ui::escape_html(row["name"].as<std::string>()) +
                        "</td><td data-label=\"Username\">" + ui::escape_html(row["username"].as<std::string>()) +
                        "</td><td data-label=\"Requested\">" + row["requested_on"].as<std::string>() + "</td><td data-label=\"Actions\">"
                        "<a class=\"w3-button w3-small w3-teal w3-round\" href=\"/loans/requests/" +
                        ui::escape_html(request_id) + "/approve\">Approve</a> "
                        "<a class=\"w3-button w3-small w3-red w3-round\" href=\"/loans/requests/" +
                        ui::escape_html(request_id) + "/reject\">Reject</a></td></tr>";
                }
                if (request_rows.empty()) request_rows =
                    "<tr><td colspan=\"5\" class=\"w3-center\">No pending requests.</td></tr>";
                std::string notice;
                const std::string status = value(req.url_params, "status");
                if (status == "borrowed") notice = "Loan recorded.";
                else if (status == "returned") notice = "Return recorded. The fine has been calculated.";
                else if (status == "approved") notice = "Loan request approved.";
                else if (status == "rejected") notice = "Loan request rejected.";
                const std::string notice_html = notice.empty() ? "" :
                    "<div class=\"w3-panel w3-pale-green\">" + notice + "</div>";

                std::string body =
                    "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Loan management</h1>" + notice_html +
                    "<p><a class=\"w3-button w3-teal w3-round\" href=\"/loans/new\">+ Check out a book</a></p>"
                    "<h2>Loan history</h2><p class=\"w3-text-grey\">Late fee: LAK 20,000 per overdue day.</p>"
                    "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                    "<th>Loan ID</th><th>Book</th><th>Member</th><th>Checked out</th><th>Due date</th>"
                    "<th>Status</th><th>Fine</th><th>Actions</th></tr></thead><tbody>" +
                    rows + "</tbody></table></div>"
                    "<section class=\"profile-history\"><h2>Pending physical-loan requests</h2>"
                    "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                    "<th>Book</th><th>Member</th><th>Username</th><th>Requested</th><th>Actions</th>"
                    "</tr></thead><tbody>" + request_rows + "</tbody></table></div></section></div>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Loans", body, user.username, user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Loans page failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load loan records.", 500);
            }
        });

    CROW_ROUTE(app, "/loans/new").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_superuser(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result book_result = txn.exec(
                    "SELECT book_id, title, quantity - borrowed_count AS available "
                    "FROM books WHERE book_type = 'physical' AND quantity > borrowed_count ORDER BY title");
                const pqxx::result member_result = txn.exec(
                    "SELECT member_id, name FROM members ORDER BY name");
                const std::string due_date = txn.exec(
                    "SELECT (CURRENT_DATE + 14)::text")[0][0].as<std::string>();
                const std::string min_due_date = txn.exec(
                    "SELECT (CURRENT_DATE + 1)::text")[0][0].as<std::string>();

                std::string book_options;
                for (const auto& row : book_result) {
                    book_options += "<option value=\"" + ui::escape_html(row["book_id"].as<std::string>()) +
                        "\">" + ui::escape_html(row["title"].as<std::string>()) + " (" +
                        row["available"].as<std::string>() + " available)</option>";
                }
                std::string member_options;
                for (const auto& row : member_result) {
                    member_options += "<option value=\"" + ui::escape_html(row["member_id"].as<std::string>()) +
                        "\">" + ui::escape_html(row["name"].as<std::string>()) + " (" +
                        ui::escape_html(row["member_id"].as<std::string>()) + ")</option>";
                }
                const std::string body =
                    "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Check out a book</h1>"
                    "<form method=\"POST\" action=\"/loans\" class=\"standalone-form\">"
                    "<input type=\"hidden\" name=\"csrf_token\" value=\"{{csrf_token}}\">"
                    "<p><label>Book</label><select class=\"w3-select w3-border\" name=\"book_id\" required>" +
                    (book_options.empty() ? "<option value=\"\">No books available</option>" : book_options) +
                    "</select></p><p><label>Member</label><select class=\"w3-select w3-border\" "
                    "name=\"member_id\" required>" +
                    (member_options.empty() ? "<option value=\"\">Add a member first</option>" : member_options) +
                    "</select></p><p><label>Due date</label><input class=\"w3-input w3-border\" type=\"date\" "
                    "name=\"due_date\" min=\"" + min_due_date + "\" value=\"" + due_date + "\" required></p>"
                    "<button class=\"w3-button w3-teal w3-round\" type=\"submit\"" +
                    (book_options.empty() || member_options.empty() ? " disabled" : "") +
                    ">Check out</button> <a class=\"w3-button w3-light-grey w3-round\" "
                    "href=\"/loans\">Cancel</a></form></div>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Check out a book", body, user.username,
                                                         user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "New loan form failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load the checkout form.", 500);
            }
        });

    CROW_ROUTE(app, "/loans").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            if (!require_superuser(res, user)) return;
            const std::string book_id = form_value(req, "book_id");
            const std::string member_id = form_value(req, "member_id");
            const std::string due_date = form_value(req, "due_date");
            if (book_id.empty() || member_id.empty() || !valid_date(due_date)) {
                render_error(res, user, "Select a book and member, and enter a valid due date.");
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const bool valid_due_date = txn.exec_params(
                    "SELECT $1::date >= CURRENT_DATE + 1", due_date)[0][0].as<bool>();
                if (!valid_due_date) {
                    txn.abort();
                    render_error(res, user, "The due date must be tomorrow or later.");
                    return;
                }
                const pqxx::result book = txn.exec_params(
                    "SELECT quantity, borrowed_count, book_type FROM books "
                    "WHERE book_id = $1 FOR UPDATE", book_id);
                if (book.empty()) {
                    txn.abort();
                    render_error(res, user, "The selected book was not found.");
                    return;
                }
                if (book[0]["book_type"].as<std::string>() != "physical") {
                    txn.abort();
                    render_error(res, user, "Only Physical Books can be checked out.");
                    return;
                }
                if (book[0]["borrowed_count"].as<int>() >= book[0]["quantity"].as<int>()) {
                    txn.abort();
                    render_error(res, user, "All copies of this book are currently on loan.");
                    return;
                }
                const std::string borrow_id = new_borrow_id();
                txn.exec_params(
                    "INSERT INTO borrow_records (borrow_id, book_id, member_id, borrow_date, due_date) "
                    "VALUES ($1, $2, $3, CURRENT_DATE, $4::date)",
                    borrow_id, book_id, member_id, due_date);
                txn.exec_params("UPDATE books SET borrowed_count = borrowed_count + 1 WHERE book_id = $1",
                                book_id);
                txn.commit();
                res.redirect("/loans?status=borrowed");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Create loan failed: " << error.what() << '\n';
                render_error(res, user, "Unable to check out this book. Verify the member and due date.");
            }
        });

    CROW_ROUTE(app, "/loans/<string>/return").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& borrow_id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_superuser(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result record = txn.exec_params(
                    "SELECT b.title, m.name, br.due_date::text, br.returned "
                    "FROM borrow_records br JOIN books b ON b.book_id = br.book_id "
                    "JOIN members m ON m.member_id = br.member_id WHERE br.borrow_id = $1", borrow_id);
                if (record.empty() || record[0]["returned"].as<bool>()) {
                    render_error(res, user, "Active loan record not found.", 404);
                    return;
                }
                const std::string message = "Record the return of <strong>" +
                    ui::escape_html(record[0]["title"].as<std::string>()) + "</strong> for " +
                    ui::escape_html(record[0]["name"].as<std::string>()) + "? Due date: " +
                    record[0]["due_date"].as<std::string>() + ".";
                render_confirmation(res, user, "Confirm book return", message,
                    "/loans/" + borrow_id + "/return", "Confirm return");
            } catch (const std::exception& error) {
                std::cerr << "Return confirmation failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load the return confirmation.", 500);
            }
        });

    CROW_ROUTE(app, "/loans/<string>/return").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, const std::string& borrow_id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            if (!require_superuser(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result record = txn.exec_params(
                    "SELECT book_id, returned FROM borrow_records WHERE borrow_id = $1 FOR UPDATE", borrow_id);
                if (record.empty()) {
                    txn.abort();
                    render_error(res, user, "Loan record not found.", 404);
                    return;
                }
                if (record[0]["returned"].as<bool>()) {
                    txn.abort();
                    render_error(res, user, "This loan has already been returned.");
                    return;
                }
                const std::string book_id = record[0]["book_id"].as<std::string>();
                const pqxx::result updated = txn.exec_params(
                    "UPDATE borrow_records SET returned = TRUE, return_date = CURRENT_DATE, "
                    "fine = GREATEST(CURRENT_DATE - due_date, 0) * 20000 "
                    "WHERE borrow_id = $1 AND returned = FALSE", borrow_id);
                if (updated.affected_rows() != 1) {
                    txn.abort();
                    render_error(res, user, "Unable to update the loan status.");
                    return;
                }
                const pqxx::result stock = txn.exec_params(
                    "UPDATE books SET borrowed_count = borrowed_count - 1 "
                    "WHERE book_id = $1 AND borrowed_count > 0", book_id);
                if (stock.affected_rows() != 1) {
                    txn.abort();
                    throw std::runtime_error("Book availability counter is inconsistent");
                }
                txn.commit();
                res.redirect("/loans?status=returned");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Return loan failed: " << error.what() << '\n';
                render_error(res, user, "Unable to return this book. Please try again.", 500);
            }
        });

    CROW_ROUTE(app, "/loans/requests").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            if (user.role != "member") {
                res.code = 403;
                res.end();
                return;
            }
            const std::string book_id = form_value(req, "book_id");
            if (book_id.empty()) {
                render_error(res, user, "Choose a book to request.");
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result member = txn.exec_params(
                    "SELECT member_id FROM members WHERE account_user_id = $1", user.id);
                if (member.empty()) {
                    txn.abort();
                    render_error(res, user, "Your member profile is not available.", 500);
                    return;
                }
                const std::string member_id = member[0]["member_id"].as<std::string>();
                const pqxx::result book = txn.exec_params(
                    "SELECT quantity, borrowed_count, book_type FROM books "
                    "WHERE book_id = $1 FOR UPDATE", book_id);
                if (book.empty()) {
                    txn.abort();
                    render_error(res, user, "Book not found.", 404);
                    return;
                }
                if (book[0]["book_type"].as<std::string>() != "physical") {
                    txn.abort();
                    render_error(res, user, "Only Physical Books can be requested for a loan.");
                    return;
                }
                if (book[0]["quantity"].as<int>() <= book[0]["borrowed_count"].as<int>()) {
                    txn.abort();
                    render_error(res, user, "No physical copies are currently available.");
                    return;
                }
                const bool existing = txn.exec_params(
                    "SELECT EXISTS (SELECT 1 FROM loan_requests WHERE user_id = $1 AND book_id = $2 "
                    "AND status = 'pending') OR EXISTS (SELECT 1 FROM borrow_records "
                    "WHERE member_id = $3 AND book_id = $2 AND returned = FALSE)",
                    user.id, book_id, member_id)[0][0].as<bool>();
                if (existing) {
                    txn.abort();
                    render_error(res, user, "You already have a pending request or active loan for this book.");
                    return;
                }
                txn.exec_params(
                    "INSERT INTO loan_requests (request_id, book_id, member_id, user_id) VALUES ($1, $2, $3, $4)",
                    new_request_id(), book_id, member_id, user.id);
                txn.commit();
                res.redirect("/loans?status=requested");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Create loan request failed: " << error.what() << '\n';
                render_error(res, user, "Unable to submit your loan request.", 500);
            }
        });

    CROW_ROUTE(app, "/loans/requests/<string>/approve").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& request_id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_superuser(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result request = txn.exec_params(
                    "SELECT b.title, m.name, lr.status FROM loan_requests lr "
                    "JOIN books b ON b.book_id = lr.book_id "
                    "JOIN members m ON m.member_id = lr.member_id WHERE lr.request_id = $1", request_id);
                if (request.empty() || request[0]["status"].as<std::string>() != "pending") {
                    render_error(res, user, "Pending request not found.", 404);
                    return;
                }
                const std::string message = "Approve the physical-book request for <strong>" +
                    ui::escape_html(request[0]["title"].as<std::string>()) + "</strong> from " +
                    ui::escape_html(request[0]["name"].as<std::string>()) + "?";
                render_confirmation(res, user, "Approve loan request", message,
                    "/loans/requests/" + request_id + "/approve", "Approve request");
            } catch (const std::exception& error) {
                std::cerr << "Approve confirmation failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load the approval confirmation.", 500);
            }
        });

    CROW_ROUTE(app, "/loans/requests/<string>/approve").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, const std::string& request_id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            if (!require_superuser(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result request = txn.exec_params(
                    "SELECT book_id, member_id, status FROM loan_requests WHERE request_id = $1 FOR UPDATE",
                    request_id);
                if (request.empty() || request[0]["status"].as<std::string>() != "pending") {
                    txn.abort();
                    render_error(res, user, "Pending request not found.", 404);
                    return;
                }
                const std::string book_id = request[0]["book_id"].as<std::string>();
                const std::string member_id = request[0]["member_id"].as<std::string>();
                const pqxx::result book = txn.exec_params(
                    "SELECT quantity, borrowed_count, book_type FROM books "
                    "WHERE book_id = $1 FOR UPDATE", book_id);
                if (book.empty()) {
                    txn.abort();
                    render_error(res, user, "The requested book was not found.");
                    return;
                }
                if (book[0]["book_type"].as<std::string>() != "physical") {
                    txn.abort();
                    render_error(res, user, "Only Physical Books can be approved for a loan.");
                    return;
                }
                if (book[0]["quantity"].as<int>() <= book[0]["borrowed_count"].as<int>()) {
                    txn.abort();
                    render_error(res, user, "No physical copies are currently available.");
                    return;
                }
                const std::string borrow_id = new_borrow_id();
                txn.exec_params(
                    "INSERT INTO borrow_records (borrow_id, book_id, member_id, borrow_date, due_date) "
                    "VALUES ($1, $2, $3, CURRENT_DATE, CURRENT_DATE + 14)",
                    borrow_id, book_id, member_id);
                txn.exec_params(
                    "UPDATE books SET borrowed_count = borrowed_count + 1 WHERE book_id = $1", book_id);
                txn.exec_params(
                    "UPDATE loan_requests SET status = 'approved', processed_by = $1, "
                    "processed_at = NOW(), borrow_id = $2 WHERE request_id = $3",
                    user.id, borrow_id, request_id);
                txn.commit();
                res.redirect("/loans?status=approved");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Approve loan request failed: " << error.what() << '\n';
                render_error(res, user, "Unable to approve this request.", 500);
            }
        });

    CROW_ROUTE(app, "/loans/requests/<string>/reject").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& request_id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_superuser(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result request = txn.exec_params(
                    "SELECT b.title, m.name, lr.status FROM loan_requests lr "
                    "JOIN books b ON b.book_id = lr.book_id "
                    "JOIN members m ON m.member_id = lr.member_id WHERE lr.request_id = $1", request_id);
                if (request.empty() || request[0]["status"].as<std::string>() != "pending") {
                    render_error(res, user, "Pending request not found.", 404);
                    return;
                }
                const std::string message = "Reject the physical-book request for <strong>" +
                    ui::escape_html(request[0]["title"].as<std::string>()) + "</strong> from " +
                    ui::escape_html(request[0]["name"].as<std::string>()) + "?";
                render_confirmation(res, user, "Reject loan request", message,
                    "/loans/requests/" + request_id + "/reject", "Reject request", "w3-red");
            } catch (const std::exception& error) {
                std::cerr << "Reject confirmation failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load the rejection confirmation.", 500);
            }
        });

    CROW_ROUTE(app, "/loans/requests/<string>/reject").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, const std::string& request_id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            if (!require_superuser(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result updated = txn.exec_params(
                    "UPDATE loan_requests SET status = 'rejected', processed_by = $1, processed_at = NOW() "
                    "WHERE request_id = $2 AND status = 'pending'", user.id, request_id);
                if (updated.affected_rows() != 1) {
                    txn.abort();
                    render_error(res, user, "Pending request not found.", 404);
                    return;
                }
                txn.commit();
                res.redirect("/loans?status=rejected");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Reject loan request failed: " << error.what() << '\n';
                render_error(res, user, "Unable to reject this request.", 500);
            }
        });
}

} // namespace loans
