#include "auth/auth_routes.hpp"
#include "ui/layout.hpp"

#include <crow/multipart_view.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace auth {
namespace {

constexpr int kPbkdf2Iterations = 210000;
constexpr int kHashBytes = 32;
constexpr auto kSessionLifetime = std::chrono::hours(12);
constexpr auto kSetupTokenLifetime = std::chrono::minutes(15);

struct StoredSession {
    SessionUser user;
    std::chrono::steady_clock::time_point expires_at;
};

std::mutex g_session_mutex;
std::unordered_map<std::string, StoredSession> g_sessions;
std::mutex g_setup_token_mutex;
std::unordered_map<std::string, std::chrono::steady_clock::time_point> g_setup_tokens;

std::string to_hex(const unsigned char* data, size_t size) {
    std::ostringstream result;
    result << std::hex << std::setfill('0');
    for (size_t i = 0; i < size; ++i) result << std::setw(2) << static_cast<int>(data[i]);
    return result.str();
}

bool from_hex(const std::string& value, std::vector<unsigned char>& output) {
    if (value.empty() || value.size() % 2 != 0) return false;
    output.clear();
    for (size_t i = 0; i < value.size(); i += 2) {
        unsigned int byte = 0;
        std::istringstream input(value.substr(i, 2));
        input >> std::hex >> byte;
        if (input.fail() || byte > 255) return false;
        output.push_back(static_cast<unsigned char>(byte));
    }
    return true;
}

std::string random_hex(size_t bytes) {
    std::vector<unsigned char> data(bytes);
    if (RAND_bytes(data.data(), static_cast<int>(data.size())) != 1) {
        throw std::runtime_error("Secure random generator failed");
    }
    return to_hex(data.data(), data.size());
}

SessionUser store_session(SessionUser user, std::string& token) {
    user.authenticated = true;
    user.csrf_token = random_hex(32);
    token = random_hex(32);
    std::lock_guard<std::mutex> lock(g_session_mutex);
    const auto now = std::chrono::steady_clock::now();
    for (auto it = g_sessions.begin(); it != g_sessions.end();) {
        if (it->second.expires_at <= now) it = g_sessions.erase(it);
        else ++it;
    }
    g_sessions[token] = {user, now + kSessionLifetime};
    return user;
}

void invalidate_user_sessions(int user_id, const std::string& keep_token = "") {
    std::lock_guard<std::mutex> lock(g_session_mutex);
    for (auto it = g_sessions.begin(); it != g_sessions.end();) {
        if (it->second.user.id == user_id && it->first != keep_token) {
            it = g_sessions.erase(it);
        } else {
            ++it;
        }
    }
}

bool has_superuser(Database& db) {
    auto conn = db.connect();
    pqxx::nontransaction txn(conn);
    return txn.exec("SELECT EXISTS (SELECT 1 FROM users WHERE role = 'superuser')")[0][0].as<bool>();
}

std::string issue_setup_token() {
    const std::string token = random_hex(32);
    std::lock_guard<std::mutex> lock(g_setup_token_mutex);
    const auto now = std::chrono::steady_clock::now();
    for (auto it = g_setup_tokens.begin(); it != g_setup_tokens.end();) {
        if (it->second <= now) it = g_setup_tokens.erase(it);
        else ++it;
    }
    if (g_setup_tokens.size() >= 128) g_setup_tokens.erase(g_setup_tokens.begin());
    g_setup_tokens[token] = now + kSetupTokenLifetime;
    return token;
}

bool consume_setup_token(const std::string& token) {
    if (token.empty()) return false;
    std::lock_guard<std::mutex> lock(g_setup_token_mutex);
    const auto it = g_setup_tokens.find(token);
    if (it == g_setup_tokens.end()) return false;
    const bool valid = it->second > std::chrono::steady_clock::now();
    g_setup_tokens.erase(it);
    return valid;
}

bool valid_setup_username(const std::string& username) {
    return username.size() >= 3 && username.size() <= 32 &&
        std::all_of(username.begin(), username.end(), [](unsigned char ch) {
            return std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.';
        });
}

std::string normalize_email(const std::string& email) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    const auto first = std::find_if(email.begin(), email.end(), not_space);
    if (first == email.end()) return {};
    const auto last = std::find_if(email.rbegin(), email.rend(), not_space).base();
    std::string normalized(first, last);
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return normalized;
}

std::string setup_body(const std::string& csrf_token, const std::string& error_message = "") {
    std::string error_box;
    if (!error_message.empty()) {
        error_box = "<div class=\"w3-panel w3-pale-red w3-round\">" +
                    ui::escape_html(error_message) + "</div>";
    }
    return ui::render_template("templates/setup.html", {
        {"csrf_token", ui::escape_html(csrf_token)},
        {"error_box", error_box}
    });
}

void render_setup_page(crow::response& res, const std::string& error_message = "", int status = 200) {
    const std::string body = setup_body(issue_setup_token(), error_message);
    res.code = status;
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_page("Initial superuser setup", body));
    res.end();
}

void render_setup_unavailable(crow::response& res) {
    res.code = 410;
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_page("Setup unavailable",
        "<section class=\"auth-card\"><p class=\"eyebrow\">SETUP COMPLETE</p>"
        "<h1>A superuser already exists</h1>"
        "<p class=\"auth-description\">Initial setup is closed. Sign in with an existing account.</p>"
        "<a class=\"w3-button w3-teal\" href=\"/login\">Go to login</a></section>"));
    res.end();
}

std::string hash_password(const std::string& password) {
    if (password.size() > 4096) throw std::runtime_error("Password is too long");
    const std::string salt = random_hex(16);
    std::vector<unsigned char> salt_bytes;
    std::vector<unsigned char> hash(kHashBytes);
    if (!from_hex(salt, salt_bytes) ||
        PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                          salt_bytes.data(), static_cast<int>(salt_bytes.size()),
                          kPbkdf2Iterations, EVP_sha256(), kHashBytes, hash.data()) != 1) {
        throw std::runtime_error("Password hashing failed");
    }
    return "pbkdf2_sha256$" + std::to_string(kPbkdf2Iterations) + "$" + salt + "$" +
           to_hex(hash.data(), hash.size());
}

std::string legacy_hash(const std::string& password, const std::string& salt) {
    size_t value = std::hash<std::string>{}(salt + ":" + password);
    std::ostringstream result;
    result << std::hex << value;
    return result.str();
}

bool verify_password(const std::string& password, const std::string& stored, bool& needs_upgrade) {
    needs_upgrade = false;
    if (password.size() > 4096) return false;
    const std::string prefix = "pbkdf2_sha256$";
    if (stored.compare(0, prefix.size(), prefix) == 0) {
        const size_t iterations_end = stored.find('$', prefix.size());
        const size_t salt_end = iterations_end == std::string::npos
            ? std::string::npos : stored.find('$', iterations_end + 1);
        if (iterations_end == std::string::npos || salt_end == std::string::npos) return false;

        int iterations = 0;
        try {
            size_t parsed = 0;
            iterations = std::stoi(stored.substr(prefix.size(), iterations_end - prefix.size()), &parsed);
            if (parsed != iterations_end - prefix.size() || iterations < 10000 || iterations > 1000000) {
                return false;
            }
        } catch (const std::exception&) {
            return false;
        }

        std::vector<unsigned char> salt;
        std::vector<unsigned char> expected;
        if (!from_hex(stored.substr(iterations_end + 1, salt_end - iterations_end - 1), salt) ||
            !from_hex(stored.substr(salt_end + 1), expected) || expected.size() != kHashBytes) {
            return false;
        }
        std::vector<unsigned char> actual(expected.size());
        if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()), salt.data(),
                              static_cast<int>(salt.size()), iterations, EVP_sha256(),
                              static_cast<int>(actual.size()), actual.data()) != 1) {
            throw std::runtime_error("Password verification failed");
        }
        return CRYPTO_memcmp(actual.data(), expected.data(), expected.size()) == 0;
    }

    // Upgrade hashes created by the original application after a successful login.
    const size_t colon = stored.find(':');
    if (colon == std::string::npos) {
        if (stored.size() != password.size() ||
            CRYPTO_memcmp(stored.data(), password.data(), stored.size()) != 0) {
            return false;
        }
        needs_upgrade = true;
        return true;
    }
    const std::string expected = stored.substr(colon + 1);
    const std::string actual = legacy_hash(password, stored.substr(0, colon));
    if (actual.size() != expected.size() ||
        CRYPTO_memcmp(actual.data(), expected.data(), actual.size()) != 0) {
        return false;
    }
    needs_upgrade = true;
    return true;
}

std::string render_login_body(const std::string& error_msg = "", bool setup_available = false) {
    std::string error_box;
    if (!error_msg.empty()) {
        error_box = "<div class=\"w3-panel w3-red w3-round\">" + ui::escape_html(error_msg) + "</div>";
    }
    const std::string setup_link = setup_available
        ? "<p class=\"setup-notice\">No superuser is set up yet. "
          "<a href=\"/setup\">/setup - Create the first superuser</a></p>"
        : "";
    const std::string registration_link =
        "<p class=\"auth-footnote\">New to the library? <a href=\"/register\">Create an account</a></p>";
    return ui::render_template("templates/login.html", {
        {"error_box", error_box},
        {"setup_link", setup_link},
        {"registration_link", registration_link}
    });
}

void render_login(crow::response& res, const std::string& message, int status = 200,
                 bool setup_available = false) {
    res.code = status;
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_page("Log in", render_login_body(message, setup_available)));
    res.end();
}

std::string registration_body(const std::string& token, const std::string& error_message = "") {
    std::string error_box;
    if (!error_message.empty()) {
        error_box = "<div class=\"w3-panel w3-pale-red w3-round\">" +
                    ui::escape_html(error_message) + "</div>";
    }
    return ui::render_template("templates/register.html", {
        {"csrf_token", ui::escape_html(token)},
        {"error_box", error_box}
    });
}

void render_registration(crow::response& res, const std::string& message = "", int status = 200) {
    res.code = status;
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_page("Create an account", registration_body(issue_setup_token(), message)));
    res.end();
}

bool valid_email(const std::string& email) {
    const size_t at = email.find('@');
    return email.size() <= 255 && at != std::string::npos && at > 0 &&
           at + 1 < email.size() && email.find('@', at + 1) == std::string::npos;
}

std::string avatar_directory() {
    const char* configured = std::getenv("PDF_STORAGE_DIR");
    return configured && configured[0] ? configured : "/data/pdfs";
}

std::string random_avatar_filename(const std::string& extension) {
    return "avatar-" + random_hex(32) + extension;
}

bool valid_avatar_image(const std::string_view body, const std::string& filename,
                        const std::string& mime_type, std::string& extension) {
    if (body.empty() || body.size() > 5 * 1024 * 1024) return false;
    const size_t dot = filename.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string supplied_extension = filename.substr(dot);
    std::transform(supplied_extension.begin(), supplied_extension.end(), supplied_extension.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

    if (mime_type == "image/jpeg" && (supplied_extension == ".jpg" || supplied_extension == ".jpeg") &&
        body.size() >= 3 && static_cast<unsigned char>(body[0]) == 0xff &&
        static_cast<unsigned char>(body[1]) == 0xd8 && static_cast<unsigned char>(body[2]) == 0xff) {
        extension = ".jpg";
        return true;
    }
    if (mime_type == "image/png" && supplied_extension == ".png" &&
        body.size() >= 8 && body.substr(0, 8) == "\x89PNG\r\n\x1a\n") {
        extension = ".png";
        return true;
    }
    if (mime_type == "image/webp" && supplied_extension == ".webp" &&
        body.size() >= 12 && body.substr(0, 4) == "RIFF" && body.substr(8, 4) == "WEBP") {
        extension = ".webp";
        return true;
    }
    return false;
}

bool valid_avatar_filename(const std::string& filename) {
    if (filename.size() != 75 && filename.size() != 76) return false;
    if (filename.compare(0, 7, "avatar-") != 0) return false;
    const std::string extension = filename.substr(71);
    if (extension != ".jpg" && extension != ".png" && extension != ".webp") return false;
    return std::all_of(filename.begin() + 7, filename.begin() + 71, [](unsigned char ch) {
        return std::isxdigit(ch);
    });
}

bool valid_multipart_csrf(crow::multipart::message_view& message,
                          const SessionUser& user) {
    const std::string_view supplied = message.get_part_by_name("csrf_token").body;
    return supplied.size() == user.csrf_token.size() &&
        CRYPTO_memcmp(supplied.data(), user.csrf_token.data(), supplied.size()) == 0;
}

void render_avatar_error(crow::response& res, const SessionUser& user,
                         const std::string& message, int status) {
    res.code = status;
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_authenticated_page(
        "Avatar upload", "<div class=\"w3-panel w3-pale-red\">" + ui::escape_html(message) +
        "</div><p><a href=\"/profile\">Back to my profile</a></p>",
        user.username, user.csrf_token, user.role));
    res.end();
}

void render_password_error(crow::response& res, const SessionUser& user,
                           const std::string& message, int status = 400) {
    res.code = status;
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_authenticated_page(
        "Password", "<div class=\"w3-panel w3-pale-red\">" + ui::escape_html(message) +
        "</div><p><a href=\"/profile/password\">Back to password settings</a></p>",
        user.username, user.csrf_token, user.role));
    res.end();
}

void render_user_profile(crow::response& res, Database& db, const SessionUser& viewer,
                         int profile_user_id, const std::string& status = "") {
    try {
        auto conn = db.connect();
        pqxx::nontransaction txn(conn);
        const pqxx::result users = txn.exec_params(
            "SELECT id, username, name, last_name, email, phone, role, avatar_path, "
            "created_at::date::text AS joined "
            "FROM users WHERE id = $1",
            profile_user_id);
        if (users.empty()) {
            res.code = 404;
            res.set_header("Content-Type", "text/html; charset=utf-8");
            res.write(ui::render_authenticated_page(
                "Profile not found",
                "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Profile not found</h1>"
                "<p>This user account does not exist.</p><a href=\"/profile\">Back to my profile</a></div>",
                viewer.username, viewer.csrf_token, viewer.role));
            res.end();
            return;
        }

        const auto& profile = users[0];
        const int profile_id = profile["id"].as<int>();
        const std::string role = profile["role"].as<std::string>();
        const std::string full_name = profile["name"].as<std::string>() + " " +
                                      profile["last_name"].as<std::string>();
        const std::string avatar_url = profile["avatar_path"].is_null()
            ? "" : "/users/" + std::to_string(profile_id) + "/avatar";
        std::string history;
        if (role == "member") {
            const pqxx::result requests = txn.exec_params(
                "SELECT b.book_id, b.title, lr.request_date::date::text AS requested, lr.status, "
                "COALESCE(br.due_date::text, '-') AS due "
                "FROM loan_requests lr JOIN books b ON b.book_id = lr.book_id "
                "LEFT JOIN borrow_records br ON br.borrow_id = lr.borrow_id "
                "WHERE lr.user_id = $1 ORDER BY lr.request_date DESC",
                profile_id);
            std::string request_rows;
            for (const auto& row : requests) {
                const std::string book_id = ui::escape_html(row["book_id"].as<std::string>());
                request_rows += "<tr><td data-label=\"Book\">" + ui::escape_html(row["title"].as<std::string>()) +
                    "</td><td data-label=\"Requested\">" + row["requested"].as<std::string>() +
                    "</td><td data-label=\"Status\">" + ui::escape_html(row["status"].as<std::string>()) +
                    "</td><td data-label=\"Due date\">" + row["due"].as<std::string>() +
                    "</td><td data-label=\"Details\"><a href=\"/books/detail/" + book_id +
                    "\">Book details</a></td></tr>";
            }
            if (request_rows.empty()) {
                request_rows = "<tr><td colspan=\"5\" class=\"w3-center\">No loan requests yet.</td></tr>";
            }
            const pqxx::result loans = txn.exec_params(
                "SELECT b.title, br.borrow_date::text AS borrowed, br.due_date::text AS due, "
                "br.returned, br.return_date::text AS returned_on, br.fine::BIGINT AS fine "
                "FROM borrow_records br JOIN books b ON b.book_id = br.book_id "
                "JOIN members m ON m.member_id = br.member_id "
                "WHERE m.account_user_id = $1 ORDER BY br.borrow_date DESC",
                profile_id);
            std::string loan_rows;
            for (const auto& row : loans) {
                const bool returned = row["returned"].as<bool>();
                const std::string returned_on = row["returned_on"].is_null()
                    ? "-" : row["returned_on"].as<std::string>();
                const std::string status = returned
                    ? "Returned on " + returned_on : "On loan";
                loan_rows += "<tr><td data-label=\"Book\">" + ui::escape_html(row["title"].as<std::string>()) +
                    "</td><td data-label=\"Borrowed\">" + row["borrowed"].as<std::string>() +
                    "</td><td data-label=\"Due date\">" + row["due"].as<std::string>() +
                    "</td><td data-label=\"Status\">" + status +
                    "</td><td data-label=\"Fine\">LAK " +
                    ui::intcomma(row["fine"].as<long long>()) + "</td></tr>";
            }
            if (loan_rows.empty()) loan_rows = "<tr><td colspan=\"5\" class=\"w3-center\">No loan history yet.</td></tr>";
            history =
                "<section class=\"profile-history\"><h2>Loan requests</h2>"
                "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                "<th>Book</th><th>Requested</th><th>Status</th><th>Due date</th><th>Details</th>"
                "</tr></thead><tbody>" + request_rows + "</tbody></table></div></section>"
                "<section class=\"profile-history\"><h2>Borrowing history</h2>"
                "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                "<th>Book</th><th>Borrowed</th><th>Due date</th><th>Status</th><th>Fine</th>"
                "</tr></thead><tbody>" + loan_rows + "</tbody></table></div></section>";
        } else if (role == "author") {
            const pqxx::result books = txn.exec_params(
                "SELECT book_id, title, category, book_type FROM books "
                "WHERE owner_user_id = $1 ORDER BY title, book_id",
                profile_id);
            std::string book_rows;
            for (const auto& row : books) {
                const std::string book_id = ui::escape_html(row["book_id"].as<std::string>());
                book_rows += "<tr><td data-label=\"Book\"><a href=\"/books/detail/" + book_id + "\">" +
                    ui::escape_html(row["title"].as<std::string>()) + "</a></td><td data-label=\"Category\">" +
                    ui::escape_html(row["category"].as<std::string>()) + "</td><td data-label=\"Format\">" +
                    ui::escape_html(row["book_type"].as<std::string>()) + "</td></tr>";
            }
            if (book_rows.empty()) book_rows = "<tr><td colspan=\"3\" class=\"w3-center\">No books managed yet.</td></tr>";
            history =
                "<section class=\"profile-history\"><h2>Books managed</h2>"
                "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                "<th>Book</th><th>Category</th><th>Format</th>"
                "</tr></thead><tbody>" + book_rows + "</tbody></table></div></section>";
        } else if (role == "superuser") {
            const pqxx::result loans = txn.exec(
                "SELECT b.title, m.name AS member_name, br.borrow_date::text AS borrowed, "
                "br.due_date::text AS due, br.returned "
                "FROM borrow_records br JOIN books b ON b.book_id = br.book_id "
                "JOIN members m ON m.member_id = br.member_id "
                "ORDER BY br.borrow_date DESC, br.borrow_id DESC LIMIT 25");
            std::string loan_rows;
            for (const auto& row : loans) {
                loan_rows += "<tr><td data-label=\"Book\">" + ui::escape_html(row["title"].as<std::string>()) +
                    "</td><td data-label=\"Member\">" + ui::escape_html(row["member_name"].as<std::string>()) +
                    "</td><td data-label=\"Borrowed\">" + row["borrowed"].as<std::string>() +
                    "</td><td data-label=\"Due date\">" + row["due"].as<std::string>() +
                    "</td><td data-label=\"Status\">" +
                    std::string(row["returned"].as<bool>() ? "Returned" : "On loan") + "</td></tr>";
            }
            if (loan_rows.empty()) loan_rows = "<tr><td colspan=\"5\" class=\"w3-center\">No loan activity yet.</td></tr>";
            const pqxx::result requests = txn.exec(
                "SELECT b.title, u.username, lr.request_date::date::text AS requested, lr.status "
                "FROM loan_requests lr JOIN books b ON b.book_id = lr.book_id "
                "JOIN users u ON u.id = lr.user_id "
                "ORDER BY lr.request_date DESC LIMIT 25");
            std::string request_rows;
            for (const auto& row : requests) {
                request_rows += "<tr><td data-label=\"Book\">" + ui::escape_html(row["title"].as<std::string>()) +
                    "</td><td data-label=\"Member account\">" + ui::escape_html(row["username"].as<std::string>()) +
                    "</td><td data-label=\"Requested\">" + row["requested"].as<std::string>() +
                    "</td><td data-label=\"Status\">" + ui::escape_html(row["status"].as<std::string>()) + "</td></tr>";
            }
            if (request_rows.empty()) request_rows = "<tr><td colspan=\"4\" class=\"w3-center\">No requests yet.</td></tr>";
            history =
                "<p class=\"profile-note\">Recent system loan activity is shown here. The app does not currently record every administrative change.</p>"
                "<section class=\"profile-history\"><h2>Recent loans</h2>"
                "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                "<th>Book</th><th>Member</th><th>Borrowed</th><th>Due date</th><th>Status</th>"
                "</tr></thead><tbody>" + loan_rows + "</tbody></table></div></section>"
                "<section class=\"profile-history\"><h2>Recent loan requests</h2>"
                "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                "<th>Book</th><th>Member account</th><th>Requested</th><th>Status</th>"
                "</tr></thead><tbody>" + request_rows + "</tbody></table></div></section>";
        }

        const std::string profile_notice = status == "avatar_updated"
            ? "<div class=\"w3-panel w3-pale-green\">Avatar updated.</div>"
            : status == "password_updated"
                ? "<div class=\"w3-panel w3-pale-green\">Password changed. Other active sessions were signed out.</div>"
                : "";
        const std::string profile_actions = profile_id == viewer.id
            ? "<div class=\"profile-actions\"><a class=\"w3-button w3-light-grey w3-round\" "
              "href=\"/profile/avatar\">Change avatar</a><a class=\"w3-button w3-light-grey w3-round\" "
              "href=\"/profile/password\">Change password</a></div>"
            : "";
        const std::string body =
            "<section class=\"w3-card w3-white w3-round w3-padding profile-card\">" + profile_notice +
            "<div class=\"profile-heading\">" + ui::user_avatar(full_name, avatar_url, "profile-avatar") +
            "<div><p class=\"eyebrow\">USER PROFILE</p><h1>" + ui::escape_html(full_name) + "</h1>"
            "<span class=\"role-pill\">" + ui::escape_html(role) + "</span>"
            "</div></div>" + profile_actions +
            "<dl class=\"profile-details\">"
            "<div><dt>Username</dt><dd>" + ui::escape_html(profile["username"].as<std::string>()) + "</dd></div>"
            "<div><dt>Email</dt><dd>" + ui::escape_html(profile["email"].as<std::string>()) + "</dd></div>"
            "<div><dt>Phone</dt><dd>" + ui::escape_html(profile["phone"].as<std::string>()) + "</dd></div>"
            "<div><dt>Member since</dt><dd>" + profile["joined"].as<std::string>() + "</dd></div>"
            "</dl></section>" + history;
        res.set_header("Content-Type", "text/html; charset=utf-8");
        res.write(ui::render_authenticated_page("User profile", body, viewer.username,
                                                  viewer.csrf_token, viewer.role));
        res.end();
    } catch (const std::exception& error) {
        std::cerr << "User profile request failed: " << error.what() << '\n';
        res.code = 500;
        res.write("Unable to load this user profile.");
        res.end();
    }
}

} // namespace

std::string get_cookie(const crow::request& req, const std::string& name) {
    const std::string cookie_header = req.get_header_value("Cookie");
    size_t pos = 0;
    while (pos < cookie_header.size()) {
        while (pos < cookie_header.size() && (cookie_header[pos] == ' ' || cookie_header[pos] == ';')) ++pos;
        const size_t eq = cookie_header.find('=', pos);
        if (eq == std::string::npos) break;
        const std::string key = cookie_header.substr(pos, eq - pos);
        const size_t semi = cookie_header.find(';', eq + 1);
        const std::string value = semi == std::string::npos
            ? cookie_header.substr(eq + 1) : cookie_header.substr(eq + 1, semi - eq - 1);
        if (key == name) return value;
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
    return "";
}

SessionUser current_user(const crow::request& req, Database&) {
    const std::string token = get_cookie(req, "lib_session");
    if (token.empty()) return {};

    std::lock_guard<std::mutex> lock(g_session_mutex);
    const auto it = g_sessions.find(token);
    if (it == g_sessions.end()) return {};
    if (it->second.expires_at <= std::chrono::steady_clock::now()) {
        g_sessions.erase(it);
        return {};
    }
    return it->second.user;
}

bool valid_csrf(const crow::request& req, const SessionUser& user) {
    const auto params = req.get_body_params();
    const char* supplied = params.get("csrf_token");
    if (!supplied || supplied[0] == '\0' || std::strlen(supplied) != user.csrf_token.size()) return false;
    return CRYPTO_memcmp(supplied, user.csrf_token.data(), user.csrf_token.size()) == 0;
}

void migrate_schema(Database& db) {
    auto conn = db.connect();
    pqxx::work txn(conn);
    txn.exec(
        "CREATE TABLE IF NOT EXISTS categories ("
        "category_id BIGSERIAL PRIMARY KEY, name VARCHAR(100) NOT NULL, "
        "created_by INTEGER REFERENCES users(id) ON DELETE SET NULL, "
        "created_at TIMESTAMPTZ NOT NULL DEFAULT NOW())");
    txn.exec("CREATE UNIQUE INDEX IF NOT EXISTS idx_categories_name_ci ON categories (lower(name))");
    txn.exec(
        "INSERT INTO categories (name) "
        "SELECT DISTINCT btrim(category) FROM books WHERE btrim(category) <> '' "
        "ON CONFLICT DO NOTHING");
    txn.exec("CREATE SEQUENCE IF NOT EXISTS books_book_id_seq");
    txn.exec(
        "SELECT setval('books_book_id_seq', "
        "GREATEST(COALESCE((SELECT MAX(substring(book_id FROM 6)::BIGINT) FROM books "
        "WHERE book_id ~ '^BOOK-[0-9]{1,18}$'), 0), 1), "
        "EXISTS (SELECT 1 FROM books WHERE book_id ~ '^BOOK-[0-9]{1,18}$'))");
    txn.exec(
        "ALTER TABLE books ALTER COLUMN book_id SET DEFAULT "
        "('BOOK-' || lpad(nextval('books_book_id_seq')::text, 6, '0'))");
    txn.exec("CREATE SEQUENCE IF NOT EXISTS members_member_id_seq");
    txn.exec(
        "SELECT setval('members_member_id_seq', "
        "GREATEST(COALESCE((SELECT MAX(substring(member_id FROM 5)::BIGINT) FROM members "
        "WHERE member_id ~ '^MEM-[0-9]{1,18}$'), 0), 1), "
        "EXISTS (SELECT 1 FROM members WHERE member_id ~ '^MEM-[0-9]{1,18}$'))");
    txn.exec(
        "ALTER TABLE members ALTER COLUMN member_id SET DEFAULT "
        "('MEM-' || lpad(nextval('members_member_id_seq')::text, 6, '0'))");
    txn.exec(
        "ALTER TABLE members ADD COLUMN IF NOT EXISTS account_user_id INTEGER "
        "REFERENCES users(id) ON DELETE SET NULL");
    txn.exec(
        "CREATE UNIQUE INDEX IF NOT EXISTS idx_members_account_user "
        "ON members (account_user_id) WHERE account_user_id IS NOT NULL");
    txn.exec("ALTER TABLE books ADD COLUMN IF NOT EXISTS owner_user_id INTEGER REFERENCES users(id) ON DELETE SET NULL");
    txn.exec("ALTER TABLE books ADD COLUMN IF NOT EXISTS pdf_path TEXT");
    txn.exec("ALTER TABLE books ADD COLUMN IF NOT EXISTS description TEXT NOT NULL DEFAULT ''");
    txn.exec("ALTER TABLE books ADD COLUMN IF NOT EXISTS book_type VARCHAR(16)");
    txn.exec(
        "UPDATE books SET book_type = CASE WHEN pdf_path IS NOT NULL THEN 'ebook' ELSE 'physical' END "
        "WHERE book_type IS NULL");
    txn.exec("ALTER TABLE books ALTER COLUMN book_type SET DEFAULT 'physical'");
    txn.exec("ALTER TABLE books ALTER COLUMN book_type SET NOT NULL");
    txn.exec("ALTER TABLE books ADD COLUMN IF NOT EXISTS cover_path TEXT");
    txn.exec("ALTER TABLE books ADD COLUMN IF NOT EXISTS cover_mime_type VARCHAR(32)");
    txn.exec("ALTER TABLE users ADD COLUMN IF NOT EXISTS avatar_path TEXT");
    txn.exec("ALTER TABLE users ADD COLUMN IF NOT EXISTS avatar_mime_type VARCHAR(32)");
    txn.exec("CREATE UNIQUE INDEX IF NOT EXISTS idx_users_email_ci ON users (lower(email))");
    txn.exec(
        "DO $$ BEGIN "
        "IF NOT EXISTS (SELECT 1 FROM pg_constraint WHERE conname = 'books_book_type_check' "
        "AND conrelid = 'books'::regclass) THEN "
        "ALTER TABLE books ADD CONSTRAINT books_book_type_check "
        "CHECK (book_type IN ('ebook', 'physical')); "
        "END IF; END $$");
    txn.exec(
        "CREATE TABLE IF NOT EXISTS loan_requests ("
        "id SERIAL PRIMARY KEY, request_id VARCHAR(32) UNIQUE NOT NULL, "
        "book_id VARCHAR(32) NOT NULL REFERENCES books(book_id), "
        "member_id VARCHAR(32) NOT NULL REFERENCES members(member_id), "
        "user_id INTEGER NOT NULL REFERENCES users(id), "
        "request_date TIMESTAMPTZ NOT NULL DEFAULT NOW(), "
        "status VARCHAR(16) NOT NULL DEFAULT 'pending' "
        "CHECK (status IN ('pending', 'approved', 'rejected')), "
        "processed_by INTEGER REFERENCES users(id) ON DELETE SET NULL, "
        "processed_at TIMESTAMPTZ, borrow_id VARCHAR(32) REFERENCES borrow_records(borrow_id))");
    txn.exec("CREATE INDEX IF NOT EXISTS idx_loan_requests_status_date ON loan_requests (status, request_date)");
    txn.exec("CREATE INDEX IF NOT EXISTS idx_books_owner ON books (owner_user_id)");
    txn.commit();
}

void bootstrap_admin(Database& db, const std::string& username,
                     const std::string& password, const std::string& email) {
    const std::string normalized_email = normalize_email(email);
    auto conn = db.connect();
    pqxx::work txn(conn);
    if (!txn.exec("SELECT id FROM users WHERE role = 'superuser' LIMIT 1").empty()) {
        txn.commit();
        return;
    }

    const pqxx::result legacy_admin = txn.exec(
        "SELECT id FROM users WHERE role = 'admin' ORDER BY id LIMIT 1");
    if (!legacy_admin.empty()) {
        txn.exec_params("UPDATE users SET role = 'superuser' WHERE id = $1",
                        legacy_admin[0]["id"].as<int>());
        txn.commit();
        std::cerr << "Promoted the existing administrator account to superuser.\n";
        return;
    }

    if (username.empty() && password.empty()) {
        txn.commit();
        return;
    }
    if (username.empty() || password.empty()) {
        throw std::runtime_error("Set both ADMIN_USERNAME and ADMIN_PASSWORD, or leave both empty to use /setup.");
    }
    if (!valid_setup_username(username) || !valid_email(normalized_email)) {
        throw std::runtime_error("ADMIN_USERNAME or ADMIN_EMAIL is invalid.");
    }
    if (password.size() < 12) {
        throw std::runtime_error("ADMIN_PASSWORD must contain at least 12 characters.");
    }
    txn.exec_params(
        "INSERT INTO users (username, user_id, name, last_name, member_type, phone, email, password_hash, role) "
        "VALUES ($1, $1, 'Library', 'Administrator', 'staff', 'N/A', $2, $3, 'superuser')",
        username, normalized_email, hash_password(password));
    txn.commit();
    std::cerr << "Created initial superuser account from environment configuration.\n";
}

void register_routes(crow::SimpleApp& app, Database& db, bool secure_cookie) {
    const std::string cookie_flags = "; Path=/; HttpOnly; SameSite=Lax" +
                                    std::string(secure_cookie ? "; Secure" : "");

    CROW_ROUTE(app, "/setup").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request&, crow::response& res) {
            try {
                if (has_superuser(db)) {
                    render_setup_unavailable(res);
                    return;
                }
                render_setup_page(res);
            } catch (const std::exception& error) {
                std::cerr << "Initial setup page failed: " << error.what() << '\n';
                res.code = 500;
                res.write("Unable to check initial setup status.");
                res.end();
            }
        });

    CROW_ROUTE(app, "/setup").methods(crow::HTTPMethod::POST)(
        [&db, cookie_flags](const crow::request& req, crow::response& res) {
            const auto params = req.get_body_params();
            const char* csrf_value = params.get("csrf_token");
            if (!csrf_value || !consume_setup_token(csrf_value)) {
                render_setup_page(res, "This setup form expired. Please try again.", 403);
                return;
            }

            const auto param_value = [&params](const char* key) {
                const char* value = params.get(key);
                return value ? std::string(value) : std::string();
            };
            const std::string username = param_value("username");
            const std::string first_name = param_value("first_name");
            const std::string last_name = param_value("last_name");
            const std::string email = normalize_email(param_value("email"));
            const std::string password = param_value("password");
            const std::string confirm_password = param_value("confirm_password");
            if (!valid_setup_username(username) || first_name.empty() || first_name.size() > 255 ||
                last_name.empty() || last_name.size() > 255 || !valid_email(email) ||
                password.size() < 12 || password.size() > 4096 ||
                password != confirm_password) {
                render_setup_page(res,
                    "Check your details. Use a valid email, a 3-32 character username, and a password of at least 12 characters that matches the confirmation.",
                    400);
                return;
            }

            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                txn.exec("LOCK TABLE users IN SHARE ROW EXCLUSIVE MODE");
                if (!txn.exec("SELECT id FROM users WHERE role = 'superuser' LIMIT 1").empty()) {
                    txn.commit();
                    render_setup_unavailable(res);
                    return;
                }
                const pqxx::result created = txn.exec_params(
                    "INSERT INTO users (username, user_id, name, last_name, member_type, phone, email, password_hash, role) "
                    "VALUES ($1, $1, $2, $3, 'staff', 'N/A', $4, $5, 'superuser') RETURNING id",
                    username, first_name, last_name, email, hash_password(password));
                const int user_id = created[0]["id"].as<int>();
                txn.commit();

                SessionUser user;
                user.id = user_id;
                user.username = username;
                user.full_name = first_name + " " + last_name;
                user.role = "superuser";
                std::string session_token;
                user = store_session(std::move(user), session_token);
                res.add_header("Set-Cookie", "lib_session=" + session_token + cookie_flags);
                res.redirect("/");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Initial superuser creation failed: " << error.what() << '\n';
                render_setup_page(res, "Unable to create the superuser. The username or email may already be in use.", 400);
            }
        });

    CROW_ROUTE(app, "/login").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            if (current_user(req, db).authenticated) {
                res.redirect("/");
                res.end();
                return;
            }
            try {
                render_login(res, "", 200, !has_superuser(db));
            } catch (const std::exception& error) {
                std::cerr << "Login page failed: " << error.what() << '\n';
                render_login(res, "Unable to check account setup status.", 500);
            }
        });

    CROW_ROUTE(app, "/login").methods(crow::HTTPMethod::POST)(
        [&db, cookie_flags](const crow::request& req, crow::response& res) {
            const auto params = req.get_body_params();
            const char* email_value = params.get("email");
            const char* password_value = params.get("password");
            const std::string email = normalize_email(email_value ? email_value : "");
            const std::string password = password_value ? password_value : "";
            if (email.empty() || password.empty()) {
                render_login(res, "Please enter your email and password.", 400);
                return;
            }

            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result result = txn.exec_params(
                    "SELECT id, username, name, last_name, role, password_hash "
                    "FROM users WHERE lower(email) = $1 LIMIT 1", email);
                if (result.empty()) {
                    txn.commit();
                    render_login(res, "The email or password is incorrect.", 401);
                    return;
                }

                const std::string stored_hash = result[0]["password_hash"].as<std::string>();
                bool needs_upgrade = false;
                if (!verify_password(password, stored_hash, needs_upgrade)) {
                    txn.commit();
                    render_login(res, "The email or password is incorrect.", 401);
                    return;
                }
                if (needs_upgrade) {
                    txn.exec_params("UPDATE users SET password_hash = $1 WHERE id = $2",
                                    hash_password(password), result[0]["id"].as<int>());
                }
                txn.commit();

                SessionUser user;
                user.id = result[0]["id"].as<int>();
                user.username = result[0]["username"].as<std::string>();
                user.full_name = result[0]["name"].as<std::string>() + " " +
                                 result[0]["last_name"].as<std::string>();
                user.role = result[0]["role"].as<std::string>();
                std::string token;
                user = store_session(std::move(user), token);
                res.add_header("Set-Cookie", "lib_session=" + token + cookie_flags);
                res.redirect("/");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Login failed: " << error.what() << '\n';
                render_login(res, "Unable to log in right now. Please try again later.", 500);
            }
        });

    CROW_ROUTE(app, "/register").methods(crow::HTTPMethod::GET)(
        [](const crow::request&, crow::response& res) {
            render_registration(res);
        });

    CROW_ROUTE(app, "/register").methods(crow::HTTPMethod::POST)(
        [&db, cookie_flags](const crow::request& req, crow::response& res) {
            const auto params = req.get_body_params();
            const auto param_value = [&params](const char* key) {
                const char* value = params.get(key);
                return value ? std::string(value) : std::string();
            };
            const std::string csrf = param_value("csrf_token");
            if (!consume_setup_token(csrf)) {
                render_registration(res, "This registration form expired. Please try again.", 403);
                return;
            }
            const std::string username = param_value("username");
            const std::string first_name = param_value("first_name");
            const std::string last_name = param_value("last_name");
            const std::string email = normalize_email(param_value("email"));
            const std::string phone = param_value("phone");
            const std::string role = param_value("role");
            const std::string password = param_value("password");
            const std::string confirm_password = param_value("confirm_password");
            if (!valid_setup_username(username) || first_name.empty() || first_name.size() > 255 ||
                last_name.empty() || last_name.size() > 255 || !valid_email(email) ||
                phone.empty() || phone.size() > 50 ||
                (role != "author" && role != "member") ||
                password.size() < 12 || password.size() > 4096 ||
                password != confirm_password) {
                render_registration(res,
                    "Check your details. Use a valid email, choose Author or Member, and enter a password of at least 12 characters that matches the confirmation.",
                    400);
                return;
            }

            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result created = txn.exec_params(
                    "INSERT INTO users (username, user_id, name, last_name, member_type, phone, email, password_hash, role) "
                    "VALUES ($1, $1, $2, $3, $4, $5, $6, $7, $8) RETURNING id",
                    username, first_name, last_name, role == "member" ? "member" : "author",
                    phone, email, hash_password(password), role);
                const int user_id = created[0]["id"].as<int>();
                if (role == "member") {
                    txn.exec_params(
                        "INSERT INTO members (name, member_type, phone, account_user_id) "
                        "VALUES ($1, 'member', $2, $3)",
                        first_name + " " + last_name, phone, user_id);
                }
                txn.commit();

                SessionUser user;
                user.id = user_id;
                user.username = username;
                user.full_name = first_name + " " + last_name;
                user.role = role;
                std::string token;
                user = store_session(std::move(user), token);
                res.add_header("Set-Cookie", "lib_session=" + token + cookie_flags);
                res.redirect("/");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Registration failed: " << error.what() << '\n';
                render_registration(res, "Unable to create the account. The username, email, or member ID may already be in use.", 400);
            }
        });

    CROW_ROUTE(app, "/profile").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            render_user_profile(res, db, user, user.id,
                                req.url_params.get("status") ? req.url_params.get("status") : "");
        });

    CROW_ROUTE(app, "/profile/avatar").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = txn.exec_params(
                    "SELECT name, last_name, avatar_path FROM users WHERE id = $1", user.id);
                if (result.empty()) {
                    res.code = 404;
                    res.end();
                    return;
                }
                const std::string full_name = result[0]["name"].as<std::string>() + " " +
                                              result[0]["last_name"].as<std::string>();
                const std::string avatar_url = result[0]["avatar_path"].is_null()
                    ? "" : "/users/" + std::to_string(user.id) + "/avatar";
                const std::string body =
                    "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Change avatar</h1>"
                    "<div class=\"avatar-edit-preview\">" +
                    ui::user_avatar(full_name, avatar_url, "profile-avatar") +
                    "<p class=\"page-lede\">Upload a JPEG, PNG, or WebP image up to 5 MB.</p></div>"
                    "<form method=\"POST\" action=\"/profile/avatar\" enctype=\"multipart/form-data\" "
                    "class=\"standalone-form\"><input type=\"hidden\" name=\"csrf_token\" "
                    "value=\"{{csrf_token}}\"><p><label for=\"avatar\">Choose an image</label>"
                    "<input id=\"avatar\" class=\"w3-input w3-border\" type=\"file\" name=\"avatar\" "
                    "accept=\"image/jpeg,image/png,image/webp,.jpg,.jpeg,.png,.webp\" required></p>"
                    "<button class=\"w3-button w3-teal w3-round\" type=\"submit\">Save avatar</button> "
                    "<a class=\"w3-button w3-light-grey w3-round\" href=\"/profile\">Cancel</a></form></div>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Change avatar", body, user.username,
                                                         user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Avatar form failed: " << error.what() << '\n';
                render_avatar_error(res, user, "Unable to load the avatar form.", 500);
            }
        });

    CROW_ROUTE(app, "/profile/avatar").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            if (req.body.size() > 5 * 1024 * 1024 + 64 * 1024) {
                render_avatar_error(res, user, "Avatar images must be 5 MB or smaller.", 413);
                return;
            }

            std::filesystem::path staged_path;
            bool committed = false;
            try {
                crow::multipart::message_view message(req);
                if (!valid_multipart_csrf(message, user)) {
                    render_avatar_error(res, user, "Invalid request. Reload the page and try again.", 403);
                    return;
                }

                const crow::multipart::part_view upload = message.get_part_by_name("avatar");
                const auto& disposition = upload.get_header_object("Content-Disposition").params;
                const auto filename_it = disposition.find("filename");
                const std::string filename = filename_it == disposition.end()
                    ? "" : std::string(filename_it->second);
                std::string mime_type(upload.get_header_object("Content-Type").value);
                std::string extension;
                if (!valid_avatar_image(upload.body, filename, mime_type, extension)) {
                    render_avatar_error(res, user,
                        "Choose a valid JPEG, PNG, or WebP image no larger than 5 MB.", 400);
                    return;
                }

                const std::filesystem::path directory(avatar_directory());
                std::filesystem::create_directories(directory);
                const std::string stored_name = random_avatar_filename(extension);
                staged_path = directory / stored_name;
                {
                    std::ofstream output(staged_path, std::ios::binary | std::ios::trunc);
                    if (!output) throw std::runtime_error("Unable to create the avatar file");
                    output.write(upload.body.data(), static_cast<std::streamsize>(upload.body.size()));
                    if (!output) throw std::runtime_error("Unable to write the avatar file");
                }

                std::string previous_avatar;
                {
                    auto conn = db.connect();
                    pqxx::work txn(conn);
                    const pqxx::result previous = txn.exec_params(
                        "SELECT avatar_path FROM users WHERE id = $1 FOR UPDATE", user.id);
                    if (previous.empty()) {
                        txn.abort();
                        throw std::runtime_error("The user account no longer exists");
                    }
                    if (!previous[0]["avatar_path"].is_null()) {
                        previous_avatar = previous[0]["avatar_path"].as<std::string>();
                    }
                    txn.exec_params(
                        "UPDATE users SET avatar_path = $1, avatar_mime_type = $2 WHERE id = $3",
                        stored_name, mime_type, user.id);
                    txn.commit();
                }
                committed = true;
                if (!previous_avatar.empty() && valid_avatar_filename(previous_avatar)) {
                    std::error_code remove_error;
                    std::filesystem::remove(directory / previous_avatar, remove_error);
                    if (remove_error) {
                        std::cerr << "Unable to remove replaced avatar: "
                                  << remove_error.message() << '\n';
                    }
                }
                res.redirect("/profile?status=avatar_updated");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                if (!committed && !staged_path.empty()) {
                    std::error_code cleanup_error;
                    std::filesystem::remove(staged_path, cleanup_error);
                    if (cleanup_error) {
                        std::cerr << "Unable to clean up incomplete avatar: "
                                  << cleanup_error.message() << '\n';
                    }
                }
                std::cerr << "Avatar upload failed: " << error.what() << '\n';
                render_avatar_error(res, user, "Unable to save this avatar.", 500);
            }
        });

    CROW_ROUTE(app, "/profile/password").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            const std::string body =
                "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Change password</h1>"
                "<p class=\"page-lede\">Enter your current password and choose a new password with at least 12 characters.</p>"
                "<form method=\"POST\" action=\"/profile/password\" class=\"standalone-form\">"
                "<input type=\"hidden\" name=\"csrf_token\" value=\"{{csrf_token}}\">"
                "<p><label for=\"current-password\">Current password</label>"
                "<input id=\"current-password\" class=\"w3-input w3-border\" type=\"password\" "
                "name=\"current_password\" autocomplete=\"current-password\" required></p>"
                "<p><label for=\"new-password\">New password</label>"
                "<input id=\"new-password\" class=\"w3-input w3-border\" type=\"password\" "
                "name=\"new_password\" minlength=\"12\" maxlength=\"4096\" autocomplete=\"new-password\" required></p>"
                "<p><label for=\"confirm-password\">Confirm new password</label>"
                "<input id=\"confirm-password\" class=\"w3-input w3-border\" type=\"password\" "
                "name=\"confirm_password\" minlength=\"12\" maxlength=\"4096\" autocomplete=\"new-password\" required></p>"
                "<button class=\"w3-button w3-teal w3-round\" type=\"submit\">Change password</button> "
                "<a class=\"w3-button w3-light-grey w3-round\" href=\"/profile\">Cancel</a></form></div>";
            res.set_header("Content-Type", "text/html; charset=utf-8");
            res.write(ui::render_authenticated_page("Change password", body, user.username,
                                                     user.csrf_token, user.role));
            res.end();
        });

    CROW_ROUTE(app, "/profile/password").methods(crow::HTTPMethod::POST)(
        [&db, cookie_flags](const crow::request& req, crow::response& res) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            if (!valid_csrf(req, user)) {
                render_password_error(res, user, "Invalid request. Reload the page and try again.", 403);
                return;
            }
            const auto params = req.get_body_params();
            const auto param_value = [&params](const char* key) {
                const char* value = params.get(key);
                return value ? std::string(value) : std::string();
            };
            const std::string current_password = param_value("current_password");
            const std::string new_password = param_value("new_password");
            const std::string confirm_password = param_value("confirm_password");
            if (current_password.empty() || current_password.size() > 4096 ||
                new_password.size() < 12 || new_password.size() > 4096 ||
                new_password != confirm_password) {
                render_password_error(res, user,
                    "Enter your current password and a matching new password of at least 12 characters.");
                return;
            }

            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result account = txn.exec_params(
                    "SELECT password_hash FROM users WHERE id = $1 FOR UPDATE", user.id);
                if (account.empty()) {
                    txn.abort();
                    render_password_error(res, user, "User account not found.", 404);
                    return;
                }
                bool needs_upgrade = false;
                if (!verify_password(current_password,
                                     account[0]["password_hash"].as<std::string>(), needs_upgrade)) {
                    txn.abort();
                    render_password_error(res, user, "Current password is incorrect.", 403);
                    return;
                }
                if (current_password == new_password) {
                    txn.abort();
                    render_password_error(res, user, "Choose a new password different from your current one.");
                    return;
                }
                txn.exec_params("UPDATE users SET password_hash = $1 WHERE id = $2",
                                hash_password(new_password), user.id);
                txn.commit();

                std::string session_token;
                store_session(user, session_token);
                invalidate_user_sessions(user.id, session_token);
                res.add_header("Set-Cookie", "lib_session=" + session_token + cookie_flags);
                res.redirect("/profile?status=password_updated");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Change password failed: " << error.what() << '\n';
                render_password_error(res, user, "Unable to change your password right now.", 500);
            }
        });

    CROW_ROUTE(app, "/users/<int>/avatar").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, int profile_user_id) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.code = 401;
                res.end();
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = txn.exec_params(
                    "SELECT avatar_path, avatar_mime_type FROM users WHERE id = $1", profile_user_id);
                if (result.empty() || result[0]["avatar_path"].is_null() ||
                    result[0]["avatar_mime_type"].is_null()) {
                    res.code = 404;
                    res.end();
                    return;
                }
                const std::string filename = result[0]["avatar_path"].as<std::string>();
                const std::string mime_type = result[0]["avatar_mime_type"].as<std::string>();
                if (!valid_avatar_filename(filename) ||
                    (mime_type != "image/jpeg" && mime_type != "image/png" && mime_type != "image/webp")) {
                    throw std::runtime_error("Stored avatar metadata is invalid");
                }
                std::ifstream input(std::filesystem::path(avatar_directory()) / filename,
                                    std::ios::binary);
                if (!input) {
                    res.code = 404;
                    res.end();
                    return;
                }
                std::ostringstream contents;
                contents << input.rdbuf();
                res.set_header("Content-Type", mime_type);
                res.set_header("Content-Disposition", "inline");
                res.set_header("Cache-Control", "private, max-age=300");
                res.set_header("X-Content-Type-Options", "nosniff");
                res.write(contents.str());
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Avatar image read failed: " << error.what() << '\n';
                res.code = 500;
                res.write("Unable to load this avatar.");
                res.end();
            }
        });

    CROW_ROUTE(app, "/users/<int>/profile").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, int profile_user_id) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            if (user.role != "superuser") {
                res.code = 403;
                res.write("Forbidden");
                res.end();
                return;
            }
            render_user_profile(res, db, user, profile_user_id);
        });

    CROW_ROUTE(app, "/users/<int>/password").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, int target_user_id) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            if (user.role != "superuser") {
                res.code = 403;
                res.write("Forbidden");
                res.end();
                return;
            }
            if (target_user_id == user.id) {
                res.redirect("/profile/password");
                res.code = 303;
                res.end();
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result target = txn.exec_params(
                    "SELECT username, name, last_name FROM users WHERE id = $1", target_user_id);
                if (target.empty()) {
                    res.code = 404;
                    res.end();
                    return;
                }
                const std::string full_name = target[0]["name"].as<std::string>() + " " +
                                              target[0]["last_name"].as<std::string>();
                const std::string body =
                    "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Reset user password</h1>"
                    "<p>Set a new password for <strong>" + ui::escape_html(full_name) +
                    "</strong> (<code>" + ui::escape_html(target[0]["username"].as<std::string>()) +
                    "</code>). Their other active sessions will be signed out. Share the new password securely.</p>"
                    "<form method=\"POST\" action=\"/users/" + std::to_string(target_user_id) +
                    "/password\" class=\"standalone-form\"><input type=\"hidden\" name=\"csrf_token\" "
                    "value=\"{{csrf_token}}\"><p><label for=\"new-password\">New password</label>"
                    "<input id=\"new-password\" class=\"w3-input w3-border\" type=\"password\" "
                    "name=\"new_password\" minlength=\"12\" maxlength=\"4096\" autocomplete=\"new-password\" required></p>"
                    "<p><label for=\"confirm-password\">Confirm password</label>"
                    "<input id=\"confirm-password\" class=\"w3-input w3-border\" type=\"password\" "
                    "name=\"confirm_password\" minlength=\"12\" maxlength=\"4096\" autocomplete=\"new-password\" required></p>"
                    "<button class=\"w3-button w3-teal w3-round\" type=\"submit\">Reset password</button> "
                    "<a class=\"w3-button w3-light-grey w3-round\" href=\"/users\">Cancel</a></form></div>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Reset user password", body, user.username,
                                                         user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Password reset form failed: " << error.what() << '\n';
                res.code = 500;
                res.write("Unable to load the password reset form.");
                res.end();
            }
        });

    CROW_ROUTE(app, "/users/<int>/password").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, int target_user_id) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            if (user.role != "superuser") {
                res.code = 403;
                res.write("Forbidden");
                res.end();
                return;
            }
            if (!valid_csrf(req, user)) {
                res.code = 403;
                res.write("Invalid request. Reload the page and try again.");
                res.end();
                return;
            }
            if (target_user_id == user.id) {
                res.redirect("/profile/password");
                res.code = 303;
                res.end();
                return;
            }
            const auto params = req.get_body_params();
            const char* new_password_value = params.get("new_password");
            const char* confirm_password_value = params.get("confirm_password");
            const std::string new_password = new_password_value ? new_password_value : "";
            const std::string confirm_password = confirm_password_value ? confirm_password_value : "";
            if (new_password.size() < 12 || new_password.size() > 4096 ||
                new_password != confirm_password) {
                res.code = 400;
                res.write("Enter matching passwords with at least 12 characters.");
                res.end();
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result updated = txn.exec_params(
                    "UPDATE users SET password_hash = $1 WHERE id = $2 RETURNING id",
                    hash_password(new_password), target_user_id);
                if (updated.empty()) {
                    txn.abort();
                    res.code = 404;
                    res.write("User account not found.");
                    res.end();
                    return;
                }
                txn.commit();
                invalidate_user_sessions(target_user_id);
                res.redirect("/users?status=password_reset");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Admin password reset failed: " << error.what() << '\n';
                res.code = 500;
                res.write("Unable to reset this password right now.");
                res.end();
            }
        });

    CROW_ROUTE(app, "/users/new").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            if (user.role != "superuser") {
                res.code = 403;
                res.write("Forbidden");
                res.end();
                return;
            }
            const std::string body =
                "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Create account</h1>"
                "<p class=\"page-lede\">Users sign in with their email address. Usernames are profile handles. "
                "Only superusers can create another superuser.</p>"
                "<form method=\"POST\" action=\"/users\" class=\"standalone-form\">"
                "<input type=\"hidden\" name=\"csrf_token\" value=\"{{csrf_token}}\">"
                "<div class=\"form-grid\"><p><label>Username (profile)</label><input class=\"w3-input w3-border\" "
                "name=\"username\" minlength=\"3\" maxlength=\"32\" required></p>"
                "<p><label>First name</label><input class=\"w3-input w3-border\" "
                "name=\"first_name\" maxlength=\"255\" required></p>"
                "<p><label>Last name</label><input class=\"w3-input w3-border\" "
                "name=\"last_name\" maxlength=\"255\" required></p>"
                "<p><label>Email</label><input class=\"w3-input w3-border\" type=\"email\" "
                "name=\"email\" maxlength=\"255\" required></p>"
                "<p><label>Phone</label><input class=\"w3-input w3-border\" "
                "name=\"phone\" maxlength=\"50\" required></p>"
                "<p><label>Role</label><select class=\"w3-select w3-border\" name=\"role\">"
                "<option value=\"member\">Member</option><option value=\"author\">Author</option>"
                "<option value=\"superuser\">Superuser</option></select></p>"
                "<p><label>Temporary password</label><input class=\"w3-input w3-border\" "
                "type=\"password\" name=\"password\" minlength=\"12\" maxlength=\"4096\" required></p></div>"
                "<button class=\"w3-button w3-teal w3-round\" type=\"submit\">Create account</button> "
                "<a class=\"w3-button w3-light-grey w3-round\" href=\"/users\">Cancel</a></form></div>";
            res.set_header("Content-Type", "text/html; charset=utf-8");
            res.write(ui::render_authenticated_page("Create account", body, user.username,
                                                     user.csrf_token, user.role));
            res.end();
        });

    CROW_ROUTE(app, "/users").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            if (user.role != "superuser") {
                res.code = 403;
                res.write("Forbidden");
                res.end();
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = txn.exec(
                    "SELECT id, username, name, last_name, email, role, avatar_path FROM users "
                    "ORDER BY name, username");
                std::string rows;
                for (const auto& row : result) {
                    const int target_id = row["id"].as<int>();
                    const std::string full_name = row["name"].as<std::string>() + " " +
                                                  row["last_name"].as<std::string>();
                    const std::string avatar_url = row["avatar_path"].is_null()
                        ? "" : "/users/" + std::to_string(target_id) + "/avatar";
                    rows += "<tr><td data-label=\"Username\">" + ui::escape_html(row["username"].as<std::string>()) +
                        "</td><td data-label=\"Avatar\">" + ui::user_avatar(full_name, avatar_url, "user-list-avatar") +
                        "</td><td data-label=\"Name\">" + ui::escape_html(full_name) + "</td><td data-label=\"Email\">" +
                        ui::escape_html(row["email"].as<std::string>()) + "</td><td data-label=\"Role\">" +
                        ui::escape_html(row["role"].as<std::string>()) + "</td><td data-label=\"Profile\">"
                        "<a class=\"w3-button w3-small w3-light-grey w3-round\" href=\"/users/" +
                        std::to_string(target_id) + "/profile\">Profile &amp; history</a></td>"
                        "<td data-label=\"Password\">" +
                        std::string(target_id == user.id ? "Change it from your Profile" :
                            "<a class=\"w3-button w3-small w3-light-grey w3-round\" href=\"/users/" +
                            std::to_string(target_id) + "/password\">Reset password</a>") +
                        "</td></tr>";
                }
                const char* status_value = req.url_params.get("status");
                const std::string notice = status_value && std::string(status_value) == "created"
                    ? "<div class=\"w3-panel w3-pale-green\">Account created.</div>"
                    : status_value && std::string(status_value) == "password_reset"
                        ? "<div class=\"w3-panel w3-pale-green\">User password reset. Their other active sessions were signed out.</div>"
                        : "";
                const std::string body =
                    "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>User accounts</h1>" + notice +
                    "<p><a class=\"w3-button w3-teal w3-round\" href=\"/users/new\">+ Create account</a></p>"
                    "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr><th>Username</th><th>Avatar</th><th>Name</th><th>Email</th><th>Role</th><th>Profile</th><th>Password</th></tr></thead><tbody>" +
                    rows + "</tbody></table></div></div>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("User accounts", body, user.username,
                                                         user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "User management page failed: " << error.what() << '\n';
                res.code = 500;
                res.write("Unable to load user accounts.");
                res.end();
            }
        });

    CROW_ROUTE(app, "/users").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated) {
                res.redirect("/login");
                res.end();
                return;
            }
            if (user.role != "superuser") {
                res.code = 403;
                res.end();
                return;
            }
            if (!valid_csrf(req, user)) {
                res.code = 403;
                res.write("Invalid request. Reload the page and try again.");
                res.end();
                return;
            }
            const auto params = req.get_body_params();
            const auto param_value = [&params](const char* key) {
                const char* value = params.get(key);
                return value ? std::string(value) : std::string();
            };
            const std::string username = param_value("username");
            const std::string first_name = param_value("first_name");
            const std::string last_name = param_value("last_name");
            const std::string email = normalize_email(param_value("email"));
            const std::string phone = param_value("phone");
            const std::string role = param_value("role");
            const std::string password = param_value("password");
            if (!valid_setup_username(username) || first_name.empty() || first_name.size() > 255 ||
                last_name.empty() || last_name.size() > 255 || !valid_email(email) ||
                phone.empty() || phone.size() > 50 ||
                (role != "author" && role != "member" && role != "superuser") ||
                password.size() < 12 || password.size() > 4096) {
                res.code = 400;
                res.write("Invalid account details.");
                res.end();
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result created = txn.exec_params(
                    "INSERT INTO users (username, user_id, name, last_name, member_type, phone, email, password_hash, role) "
                    "VALUES ($1, $1, $2, $3, $4, $5, $6, $7, $8) RETURNING id",
                    username, first_name, last_name, role, phone, email, hash_password(password), role);
                if (role == "member") {
                    const int created_id = created[0]["id"].as<int>();
                    txn.exec_params(
                        "INSERT INTO members (name, member_type, phone, account_user_id) "
                        "VALUES ($1, 'member', $2, $3)",
                        first_name + " " + last_name, phone, created_id);
                }
                txn.commit();
                res.redirect("/users?status=created");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Create user failed: " << error.what() << '\n';
                res.code = 400;
                res.write("Unable to create the account. The username, email, or member ID may already be in use.");
                res.end();
            }
        });

    CROW_ROUTE(app, "/logout").methods(crow::HTTPMethod::POST)(
        [&db, cookie_flags](const crow::request& req, crow::response& res) {
            const SessionUser user = current_user(req, db);
            if (!user.authenticated || !valid_csrf(req, user)) {
                res.code = 403;
                res.end();
                return;
            }
            const std::string token = get_cookie(req, "lib_session");
            {
                std::lock_guard<std::mutex> lock(g_session_mutex);
                g_sessions.erase(token);
            }
            res.add_header("Set-Cookie", "lib_session=; Max-Age=0" + cookie_flags);
            res.redirect("/login");
            res.code = 303;
            res.end();
        });
}

} // namespace auth
