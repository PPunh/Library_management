#include "books/book_routes.hpp"

#include "auth/auth_routes.hpp"
#include "ui/layout.hpp"

#include <crow/multipart_view.h>
#include <openssl/crypto.h>
#include <openssl/rand.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace books {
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

bool can_manage(const auth::SessionUser& user) {
    return user.role == "superuser" || user.role == "author";
}

bool require_manager(crow::response& res, const auth::SessionUser& user) {
    if (can_manage(user)) return true;
    res.code = 403;
    res.write("Forbidden");
    res.end();
    return false;
}

std::string value(const crow::query_string& params, const char* key) {
    const char* item = params.get(key);
    return item ? item : "";
}

long long page_number(const std::string& text) {
    long long page = 1;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), page);
    if (text.empty() || parsed.ec != std::errc() ||
        parsed.ptr != text.data() + text.size() || page < 1) {
        return 1;
    }
    return page;
}

std::string url_encode(const std::string& text) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string encoded;
    for (const unsigned char ch : text) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            encoded += static_cast<char>(ch);
        } else {
            encoded += '%';
            encoded += hex[ch >> 4];
            encoded += hex[ch & 0x0F];
        }
    }
    return encoded;
}

std::string form_value(const crow::request& req, const char* key) {
    const auto params = req.get_body_params();
    return value(params, key);
}

std::string trim(std::string text) {
    const auto not_space = [](unsigned char ch) { return !std::isspace(ch); };
    const auto first = std::find_if(text.begin(), text.end(), not_space);
    const auto last = std::find_if(text.rbegin(), text.rend(), not_space).base();
    return first < last ? std::string(first, last) : std::string();
}

std::string category_options(Database& db, const std::string& selected = "") {
    auto conn = db.connect();
    pqxx::nontransaction txn(conn);
    const pqxx::result result = txn.exec("SELECT name FROM categories ORDER BY lower(name), name");
    std::string options = "<option value=\"\" disabled" +
        std::string(selected.empty() ? " selected" : "") + ">Select a category</option>";
    for (const auto& row : result) {
        const std::string name = row["name"].as<std::string>();
        options += "<option value=\"" + ui::escape_html(name) + "\"" +
            std::string(name == selected ? " selected" : "") + ">" +
            ui::escape_html(name) + "</option>";
    }
    return options;
}

bool category_exists(Database& db, const std::string& name) {
    auto conn = db.connect();
    pqxx::nontransaction txn(conn);
    return txn.exec_params(
        "SELECT EXISTS (SELECT 1 FROM categories WHERE name = $1)", name)[0][0].as<bool>();
}

void render_error(crow::response& res, const auth::SessionUser& user,
                  const std::string& message, int status = 400) {
    const std::string body = "<div class=\"w3-panel w3-pale-red w3-leftbar w3-border-red\">" +
        ui::escape_html(message) + "</div><p><a href=\"/books\">Back to books</a></p>";
    res.code = status;
    res.set_header("Content-Type", "text/html; charset=utf-8");
    res.write(ui::render_authenticated_page("Error", body, user.username, user.csrf_token, user.role));
    res.end();
}

std::string book_form(const auth::SessionUser& user, bool editing,
                      const std::string& categories,
                      const std::string& id = "", const std::string& title = "",
                      const std::string& author = "", const std::string& quantity = "1",
                      const std::string& book_type = "physical",
                      const std::string& description = "") {
    const std::string action = editing ? "/books/" + ui::escape_html(id) + "/edit" : "/books";
    const std::string ebook_selected = book_type == "ebook" ? " selected" : "";
    const std::string physical_selected = book_type == "physical" ? " selected" : "";
    std::string body =
        "<div class=\"w3-card w3-white w3-round w3-padding\"><h3>" +
        std::string(editing ? "Edit book" : "Add book") + "</h3>"
        "<form method=\"POST\" action=\"" + action +
        "\" enctype=\"multipart/form-data\" class=\"standalone-form\">"
        "<input type=\"hidden\" name=\"csrf_token\" value=\"{{csrf_token}}\">" +
        "<p><label>Title</label><input class=\"w3-input w3-border\" name=\"title\" maxlength=\"255\" required value=\"" +
        ui::escape_html(title) + "\"></p>"
        "<p><label>Author</label><input class=\"w3-input w3-border\" name=\"author\" maxlength=\"255\" required value=\"" +
        ui::escape_html(author) + "\"></p>"
        "<p><label>Category</label><select class=\"w3-select w3-border\" name=\"category\" required>" +
        categories + "</select> <a href=\"/categories\">Manage categories</a></p>"
        "<p><label>Short description</label><textarea class=\"w3-input w3-border\" name=\"description\" "
        "maxlength=\"3000\" rows=\"5\" placeholder=\"A short summary for readers\">" +
        ui::escape_html(description) + "</textarea></p>"
        "<p><label>Book format</label><select class=\"w3-select w3-border\" name=\"book_type\" required>"
        "<option value=\"physical\"" + physical_selected + ">Physical Book</option>"
        "<option value=\"ebook\"" + ebook_selected + ">E-Book</option></select></p>"
        "<p><label>Total physical copies (E-Books do not use this count)</label>"
        "<input class=\"w3-input w3-border\" type=\"number\" min=\"0\" name=\"quantity\" required value=\"" +
        ui::escape_html(quantity) + "\"></p>";
    body += "<p><label>Book cover (JPEG, PNG, or WebP; up to 5 MB)</label>"
        "<input class=\"w3-input w3-border\" type=\"file\" name=\"cover\" "
        "accept=\"image/jpeg,image/png,image/webp,.jpg,.jpeg,.png,.webp\"></p>"
        "<div id=\"ebook-pdf-field\"" + std::string(book_type == "ebook" ? "" : " hidden") + ">"
        "<p><label>E-Book PDF (up to 20 MB)</label>"
        "<input class=\"w3-input w3-border\" type=\"file\" name=\"pdf\" accept=\"application/pdf,.pdf\"></p>"
        "</div><p class=\"w3-text-grey\">Leave file fields empty to keep existing uploads. Selected files are saved with the book.</p>"
        "<script>const formatField=document.querySelector('[name=book_type]');"
        "const pdfField=document.getElementById('ebook-pdf-field');"
        "formatField.addEventListener('change',()=>{pdfField.hidden=formatField.value!=='ebook';});</script>"
        "<button class=\"w3-button w3-teal w3-round\" type=\"submit\">" +
        std::string(editing ? "Save book and selected files" : "Save") + "</button> "
        "<a class=\"w3-button w3-light-grey w3-round\" href=\"/books\">Cancel</a></form>";
    body += "</div>";
    return body;
}

bool parse_quantity(const std::string& input, int& quantity) {
    try {
        size_t parsed = 0;
        const long value = std::stol(input, &parsed);
        if (parsed != input.size() || value < 0 || value > std::numeric_limits<int>::max()) return false;
        quantity = static_cast<int>(value);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::string pdf_directory() {
    const char* configured = std::getenv("PDF_STORAGE_DIR");
    return configured && configured[0] ? configured : "/data/pdfs";
}

std::string random_filename() {
    unsigned char bytes[32];
    if (RAND_bytes(bytes, sizeof(bytes)) != 1) {
        throw std::runtime_error("Secure random generator failed");
    }
    static constexpr char digits[] = "0123456789abcdef";
    std::string name;
    name.reserve(sizeof(bytes) * 2 + 4);
    for (unsigned char byte : bytes) {
        name.push_back(digits[byte >> 4]);
        name.push_back(digits[byte & 0x0f]);
    }
    return name + ".pdf";
}

bool safe_pdf_filename(const std::string& name) {
    if (name.size() != 52 && name.size() != 68) return false;
    const size_t stem_size = name.size() - 4;
    return name.substr(stem_size) == ".pdf" &&
        std::all_of(name.begin(), name.begin() + stem_size,
            [](unsigned char ch) { return std::isxdigit(ch); });
}

std::string random_cover_filename(const std::string& extension) {
    unsigned char bytes[32];
    if (RAND_bytes(bytes, sizeof(bytes)) != 1) {
        throw std::runtime_error("Secure random generator failed");
    }
    static constexpr char digits[] = "0123456789abcdef";
    std::string name;
    name.reserve(sizeof(bytes) * 2 + extension.size());
    for (unsigned char byte : bytes) {
        name.push_back(digits[byte >> 4]);
        name.push_back(digits[byte & 0x0f]);
    }
    return name + extension;
}

bool safe_cover_filename(const std::string& name) {
    const size_t extension_pos = name.find('.');
    if (extension_pos != 64 || (name.substr(64) != ".jpg" &&
        name.substr(64) != ".png" && name.substr(64) != ".webp")) return false;
    return std::all_of(name.begin(), name.begin() + 64, [](unsigned char ch) {
        return std::isxdigit(ch);
    });
}

bool valid_cover_image(const std::string_view body, const std::string& filename,
                       std::string& mime_type, std::string& extension) {
    if (body.empty() || body.size() > 5 * 1024 * 1024) return false;
    const size_t dot = filename.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string supplied_extension = filename.substr(dot);
    std::transform(supplied_extension.begin(), supplied_extension.end(), supplied_extension.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (mime_type == "image/jpeg" && supplied_extension == ".jpg" &&
        body.size() >= 3 && static_cast<unsigned char>(body[0]) == 0xff &&
        static_cast<unsigned char>(body[1]) == 0xd8 && static_cast<unsigned char>(body[2]) == 0xff) {
        extension = ".jpg";
        return true;
    }
    if (mime_type == "image/jpeg" && supplied_extension == ".jpeg" &&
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

bool valid_multipart_csrf(crow::multipart::message_view& message,
                          const auth::SessionUser& user) {
    const std::string_view supplied = message.get_part_by_name("csrf_token").body;
    return supplied.size() == user.csrf_token.size() &&
        CRYPTO_memcmp(supplied.data(), user.csrf_token.data(), supplied.size()) == 0;
}

} // namespace

void register_routes(crow::SimpleApp& app, Database& db) {
    CROW_ROUTE(app, "/categories").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_manager(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = txn.exec(
                    "SELECT c.name, COALESCE(u.username, 'System') AS creator, "
                    "COUNT(b.book_id) AS book_count FROM categories c "
                    "LEFT JOIN users u ON u.id = c.created_by "
                    "LEFT JOIN books b ON b.category = c.name "
                    "GROUP BY c.category_id, c.name, u.username ORDER BY lower(c.name), c.name");
                std::string rows;
                for (const auto& row : result) {
                    rows += "<tr><td data-label=\"Category\">" + ui::escape_html(row["name"].as<std::string>()) +
                        "</td><td data-label=\"Created by\">" + ui::escape_html(row["creator"].as<std::string>()) +
                        "</td><td data-label=\"Books\">" + row["book_count"].as<std::string>() + "</td></tr>";
                }
                if (rows.empty()) rows = "<tr><td colspan=\"3\" class=\"w3-center\">No categories yet.</td></tr>";
                const std::string notice = value(req.url_params, "status") == "created"
                    ? "<div class=\"w3-panel w3-pale-green\">Category added.</div>" : "";
                const std::string body =
                    "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Book categories</h1>" + notice +
                    "<p class=\"page-lede\">Create a shared category for Authors and Superusers to use in book forms.</p>"
                    "<p><a class=\"w3-button w3-teal w3-round\" href=\"/categories/new\">+ Add category</a></p>"
                    "<div class=\"w3-responsive\"><table class=\"w3-table-all mobile-table\"><thead><tr>"
                    "<th>Category</th><th>Created by</th><th>Books</th></tr></thead><tbody>" +
                    rows + "</tbody></table></div></div>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Book categories", body, user.username,
                                                         user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Categories page failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load book categories.", 500);
            }
        });

    CROW_ROUTE(app, "/categories/new").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_manager(res, user)) return;
            const std::string body =
                "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Add category</h1>"
                "<p class=\"page-lede\">Create a shared category for Authors and Superusers to use.</p>"
                "<form method=\"POST\" action=\"/categories\" class=\"standalone-form\">"
                "<input type=\"hidden\" name=\"csrf_token\" value=\"{{csrf_token}}\">"
                "<p><label for=\"category-name\">Category name</label>"
                "<input id=\"category-name\" class=\"w3-input w3-border\" name=\"name\" maxlength=\"100\" required></p>"
                "<button class=\"w3-button w3-teal w3-round\" type=\"submit\">Add category</button> "
                "<a class=\"w3-button w3-light-grey w3-round\" href=\"/categories\">Cancel</a></form></div>";
            res.set_header("Content-Type", "text/html; charset=utf-8");
            res.write(ui::render_authenticated_page("Add category", body, user.username,
                                                     user.csrf_token, user.role));
            res.end();
        });

    CROW_ROUTE(app, "/categories").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            if (!require_manager(res, user)) return;
            const std::string name = trim(form_value(req, "name"));
            if (name.empty() || name.size() > 100) {
                render_error(res, user, "Category name is required and must be 100 characters or fewer.");
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result inserted = txn.exec_params(
                    "INSERT INTO categories (name, created_by) VALUES ($1, $2) "
                    "ON CONFLICT DO NOTHING RETURNING category_id",
                    name, user.id);
                if (inserted.empty()) {
                    txn.abort();
                    render_error(res, user, "That category already exists.", 409);
                    return;
                }
                txn.commit();
                res.redirect("/categories?status=created");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Create category failed: " << error.what() << '\n';
                render_error(res, user, "Unable to add this category.");
            }
        });

    CROW_ROUTE(app, "/books").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            try {
                const std::string search = value(req.url_params, "q");
                std::string filter = value(req.url_params, "type");
                if (filter != "ebook" && filter != "physical") filter = "all";
                std::string scope = "all";
                if (user.role == "author") {
                    scope = value(req.url_params, "scope");
                    if (scope != "others") scope = "mine";
                }
                constexpr long long page_size = 30;
                long long page = page_number(value(req.url_params, "page"));
                auto conn = db.connect();
                pqxx::work txn(conn);
                const std::string from_and_where =
                    " FROM books b LEFT JOIN users author_user ON author_user.id = b.owner_user_id "
                    "WHERE ($1 = '' OR b.title ILIKE '%' || $1 || '%' "
                    "OR b.author ILIKE '%' || $1 || '%' OR b.book_id ILIKE '%' || $1 || '%') "
                    "AND ($2 = 'all' OR b.book_type = $2) "
                    "AND ($3 = 'all' OR ($3 = 'mine' AND b.owner_user_id = $4) "
                    "OR ($3 = 'others' AND b.owner_user_id <> $4))";
                if (user.role == "author" || user.role == "member" || user.role == "superuser") {
                    const long long total_books = txn.exec_params(
                        "SELECT COUNT(*)" + from_and_where, search, filter, scope, user.id
                    )[0][0].as<long long>();
                    const long long total_pages =
                        std::max(1LL, total_books / page_size +
                            (total_books % page_size == 0 ? 0 : 1));
                    page = std::min(page, total_pages);
                    const pqxx::result result = txn.exec_params(
                        "SELECT b.book_id, b.title, b.author, b.category, b.quantity, b.borrowed_count, "
                        "b.book_type, b.pdf_path, b.cover_path, b.owner_user_id, "
                        "author_user.avatar_path AS author_avatar_path" + from_and_where +
                        " ORDER BY b.title, b.book_id LIMIT $5 OFFSET $6",
                        search, filter, scope, user.id, page_size, (page - 1) * page_size);
                    txn.commit();

                    std::string cards;
                    for (const auto& row : result) {
                        const std::string id = row["book_id"].as<std::string>();
                        const std::string title = row["title"].as<std::string>();
                        const std::string book_type = row["book_type"].as<std::string>();
                        const std::string detail_link = "<a class=\"w3-button w3-small w3-light-grey w3-round\" href=\"/books/detail/" +
                            ui::escape_html(id) + "\">Details</a>";
                        const int available = row["quantity"].as<int>() - row["borrowed_count"].as<int>();
                        const std::string author_name = row["author"].as<std::string>();
                        const std::string author_avatar = row["owner_user_id"].is_null() ||
                            row["author_avatar_path"].is_null() ? "" :
                            "/users/" + std::to_string(row["owner_user_id"].as<int>()) + "/avatar";
                        const bool can_manage_this_book = user.role == "superuser" ||
                            (user.role == "author" && !row["owner_user_id"].is_null() &&
                             row["owner_user_id"].as<int>() == user.id);
                        const std::string cover = row["cover_path"].is_null()
                            ? "<div class=\"book-cover-placeholder\"><span>No cover</span></div>"
                            : "<img class=\"book-cover\" src=\"/books/" + ui::escape_html(id) +
                              "/cover\" alt=\"Cover of " + ui::escape_html(title) + "\" loading=\"lazy\">";
                        std::string actions = detail_link;
                        if (can_manage_this_book) {
                            actions += "<a class=\"w3-button w3-small w3-blue w3-round\" href=\"/books/" +
                                ui::escape_html(id) + "/edit\">Edit</a>"
                                "<a class=\"w3-button w3-small w3-red w3-round\" href=\"/books/" +
                                ui::escape_html(id) + "/delete\">Delete</a>";
                        }
                        cards += "<article class=\"book-card\"><div class=\"book-card-art\">" + cover +
                            "<span class=\"book-format-badge\">" +
                            std::string(book_type == "ebook" ? "E-Book" : "Physical Book") +
                            "</span></div><div class=\"book-card-content\">"
                            "<p class=\"book-category\">" + ui::escape_html(row["category"].as<std::string>()) +
                            "</p><h2><a class=\"book-title-link\" href=\"/books/detail/" + ui::escape_html(id) + "\">" +
                            ui::escape_html(title) + "</a></h2><p class=\"book-author\">" +
                            ui::user_avatar(author_name, author_avatar, "book-author-avatar") +
                            "<span>by " + ui::escape_html(author_name) + "</span></p>"
                            "<p class=\"book-id\">ID: " + ui::escape_html(id) + "</p>";
                        if (book_type == "physical") {
                            cards += "<p class=\"book-availability\">" + std::to_string(available) +
                                " physical copies available</p>";
                        } else if (!row["pdf_path"].is_null()) {
                            cards += "<p class=\"book-availability\">Digital edition available</p>";
                        } else {
                            cards += "<p class=\"book-availability\">Digital edition pending upload</p>";
                        }
                        cards += "<div class=\"book-card-actions\">" + actions + "</div></div></article>";
                    }
                    if (cards.empty()) cards = "<p class=\"empty-catalog\">No books match your search.</p>";
                    std::string notice;
                    const std::string status = value(req.url_params, "status");
                    if (status == "created") {
                        notice = "Book added.";
                        const std::string generated_id = value(req.url_params, "id");
                        if (!generated_id.empty()) notice += " Generated ID: " + ui::escape_html(generated_id);
                    }
                    else if (status == "updated") notice = "Book updated.";
                    else if (status == "deleted") notice = "Book deleted.";
                    else if (status == "uploaded") notice = "E-Book PDF uploaded.";
                    else if (status == "cover_uploaded") notice = "Book cover uploaded.";
                    const std::string notice_html = notice.empty() ? "" :
                        "<div class=\"w3-panel w3-pale-green\">" + notice + "</div>";

                    std::string pagination;
                    if (total_pages > 1) {
                        const auto page_url = [&](long long target_page) {
                            return "/books?q=" + url_encode(search) + "&type=" + filter +
                                (user.role == "author" ? "&scope=" + scope : "") +
                                "&page=" + std::to_string(target_page);
                        };
                        pagination = "<nav class=\"book-pagination\" aria-label=\"Book pages\">";
                        if (page > 1) {
                            pagination += "<a class=\"w3-button w3-light-grey w3-round\" href=\"" +
                                page_url(page - 1) + "\">Previous</a>";
                        }
                        pagination += "<span>Page " + std::to_string(page) + " of " +
                            std::to_string(total_pages) + " (" + std::to_string(total_books) + " books)</span>";
                        if (page < total_pages) {
                            pagination += "<a class=\"w3-button w3-light-grey w3-round\" href=\"" +
                                page_url(page + 1) + "\">Next</a>";
                        }
                        pagination += "</nav>";
                    } else if (total_books > 0) {
                        pagination = "<p class=\"book-pagination-count\">" +
                            std::to_string(total_books) + " books</p>";
                    }

                    std::string scope_links;
                    if (user.role == "author") {
                        scope_links =
                            "<nav class=\"book-scope-nav\" aria-label=\"Book ownership\">"
                            "<a class=\"w3-button " + std::string(scope == "mine" ? "w3-teal" : "w3-light-grey") +
                            " w3-round\" href=\"/books?scope=mine\">My books</a>"
                            "<a class=\"w3-button " + std::string(scope == "others" ? "w3-teal" : "w3-light-grey") +
                            " w3-round\" href=\"/books?scope=others\">Other Authors' books</a></nav>";
                    }

                    std::string body =
                        "<div class=\"w3-card w3-white w3-round w3-padding\"><h3>" +
                        std::string(user.role == "superuser" ? "Manage books" :
                            (user.role == "author" && scope == "mine" ? "My books" :
                             (user.role == "author" ? "Other Authors' books" : "Library catalog"))) +
                        "</h3>" + notice_html + scope_links +
                        (can_manage(user) && (user.role != "author" || scope == "mine")
                            ? "<p><a class=\"w3-button w3-teal w3-round\" href=\"/books/new\">+ Add book</a></p>" : "") +
                        "<form method=\"GET\" action=\"/books\" class=\"catalog-filter\">" +
                        (user.role == "author" ? "<input type=\"hidden\" name=\"scope\" value=\"" + scope + "\">" : "") +
                        "<input class=\"w3-input w3-border\" name=\"q\" placeholder=\"Search title, author, or ID\" value=\"" +
                        ui::escape_html(search) + "\"><select class=\"w3-select w3-border\" name=\"type\">"
                        "<option value=\"all\"" + std::string(filter == "all" ? " selected" : "") + ">All formats</option>"
                        "<option value=\"ebook\"" + std::string(filter == "ebook" ? " selected" : "") + ">E-Books</option>"
                        "<option value=\"physical\"" + std::string(filter == "physical" ? " selected" : "") +
                        ">Physical Books</option></select><button class=\"w3-button w3-blue w3-round\" type=\"submit\">Filter</button></form>"
                        + pagination + "<div class=\"book-grid\">" + cards + "</div>" + pagination + "</div>";
                    res.set_header("Content-Type", "text/html; charset=utf-8");
                    res.write(ui::render_authenticated_page("Books", body, user.username, user.csrf_token, user.role));
                    res.end();
                } else {
                    res.code = 403;
                    res.write("Forbidden");
                    res.end();
                }
            } catch (const std::exception& error) {
                std::cerr << "Books page failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load books.", 500);
            }
        });

    CROW_ROUTE(app, "/books/detail/<string>").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (user.role != "member" && user.role != "superuser" && user.role != "author") {
                res.code = 403;
                res.write("Forbidden");
                res.end();
                return;
            }
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = txn.exec_params(
                    "SELECT b.book_id, b.title, b.author, b.category, b.description, b.quantity, "
                    "b.borrowed_count, b.book_type, b.pdf_path, b.cover_path, b.owner_user_id, "
                    "author_user.avatar_path AS author_avatar_path FROM books b "
                    "LEFT JOIN users author_user ON author_user.id = b.owner_user_id "
                    "WHERE b.book_id = $1",
                    id);
                if (result.empty()) {
                    render_error(res, user, "Book not found.", 404);
                    return;
                }

                const auto& row = result[0];
                const std::string title = row["title"].as<std::string>();
                const std::string book_type = row["book_type"].as<std::string>();
                const int quantity = row["quantity"].as<int>();
                const int borrowed = row["borrowed_count"].as<int>();
                const int available = quantity - borrowed;
                const std::string escaped_id = ui::escape_html(id);
                const std::string author_name = row["author"].as<std::string>();
                const std::string author_avatar = row["owner_user_id"].is_null() ||
                    row["author_avatar_path"].is_null() ? "" :
                    "/users/" + std::to_string(row["owner_user_id"].as<int>()) + "/avatar";
                const bool can_manage_this_book = user.role == "superuser" ||
                    (user.role == "author" && !row["owner_user_id"].is_null() &&
                     row["owner_user_id"].as<int>() == user.id);
                const std::string cover = row["cover_path"].is_null()
                    ? "<div class=\"book-cover-placeholder\"><span>No cover</span></div>"
                    : "<img class=\"book-detail-cover\" src=\"/books/" + escaped_id +
                      "/cover\" alt=\"Cover of " + ui::escape_html(title) + "\">";
                const std::string description = row["description"].as<std::string>();
                std::string actions;
                if (book_type == "ebook") {
                    actions = row["pdf_path"].is_null()
                        ? "<p class=\"book-unavailable\">The E-Book file has not been uploaded yet.</p>"
                        : "<a class=\"w3-button w3-teal w3-round\" href=\"/books/" + escaped_id +
                          "/read\" target=\"_blank\" rel=\"noopener\">Open and read E-Book</a>";
                } else if (user.role == "member") {
                    if (available > 0) {
                        actions = "<form method=\"POST\" action=\"/loans/requests\">"
                            "<input type=\"hidden\" name=\"csrf_token\" value=\"{{csrf_token}}\">"
                            "<input type=\"hidden\" name=\"book_id\" value=\"" + escaped_id + "\">"
                            "<button class=\"w3-button w3-blue w3-round\" type=\"submit\">Request Physical Book</button></form>";
                    } else {
                        actions = "<p class=\"book-unavailable\">No physical copies are available right now.</p>";
                    }
                }
                if (can_manage_this_book) {
                    actions += "<a class=\"w3-button w3-light-grey w3-round\" href=\"/books/" +
                        escaped_id + "/edit\">Edit book</a>";
                }

                std::string body =
                    "<section class=\"w3-card w3-white w3-round w3-padding book-detail\">"
                    "<div class=\"book-detail-art\">" + cover + "</div>"
                    "<div class=\"book-detail-content\"><p class=\"book-category\">" +
                    ui::escape_html(row["category"].as<std::string>()) +
                    "</p><p><span class=\"book-format-badge-static\">" +
                    std::string(book_type == "ebook" ? "E-Book" : "Physical Book") +
                    "</span></p><h1>" + ui::escape_html(title) + "</h1><p class=\"book-author\">" +
                    ui::user_avatar(author_name, author_avatar, "book-author-avatar") +
                    "<span>by " + ui::escape_html(author_name) + "</span></p>"
                    "<p class=\"book-id\">ID: " + escaped_id + "</p>"
                    "<section class=\"book-description\"><h2>About this book</h2><p>" +
                    (description.empty() ? "No description provided yet." : ui::escape_html(description)) +
                    "</p></section>";
                if (book_type == "physical") {
                    body += "<dl class=\"book-detail-stats\"><div><dt>Total copies</dt><dd>" +
                        std::to_string(quantity) + "</dd></div><div><dt>Currently borrowed</dt><dd>" +
                        std::to_string(borrowed) + "</dd></div><div><dt>Available</dt><dd>" +
                        std::to_string(available) + "</dd></div></dl>";
                } else {
                    body += "<p class=\"book-availability\">" +
                        std::string(row["pdf_path"].is_null()
                            ? "Digital edition is not available yet."
                            : "Digital edition is ready to read.") + "</p>";
                }
                body += "<div class=\"book-detail-actions\">" + actions +
                    "<a class=\"w3-button w3-light-grey w3-round\" href=\"/books\">Back to catalog</a>"
                    "</div></div></section>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page(title, body, user.username, user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Book detail page failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load book details.", 500);
            }
        });

    CROW_ROUTE(app, "/books/new").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_manager(res, user)) return;
            res.set_header("Content-Type", "text/html; charset=utf-8");
            res.write(ui::render_authenticated_page("Add book",
                book_form(user, false, category_options(db)), user.username, user.csrf_token, user.role));
            res.end();
        });

    CROW_ROUTE(app, "/books").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_manager(res, user)) return;
            if (req.body.size() > 25 * 1024 * 1024 + 131072) {
                render_error(res, user, "The combined cover and PDF uploads must be 25 MB or smaller.", 413);
                return;
            }

            std::filesystem::path cover_path;
            std::filesystem::path pdf_path;
            bool upload_committed = false;
            try {
                crow::multipart::message_view message(req);
                if (!valid_multipart_csrf(message, user)) {
                    res.code = 403;
                    res.write("Invalid request. Reload the page and try again.");
                    res.end();
                    return;
                }

                const std::string title(message.get_part_by_name("title").body);
                const std::string author(message.get_part_by_name("author").body);
                const std::string category(message.get_part_by_name("category").body);
                const std::string description(message.get_part_by_name("description").body);
                const std::string book_type(message.get_part_by_name("book_type").body);
                const std::string quantity_input(message.get_part_by_name("quantity").body);
                int quantity = 0;
                if (title.empty() || author.empty() || category.empty() ||
                    title.size() > 255 || author.size() > 255 || category.size() > 100 ||
                    description.size() > 3000 ||
                    (book_type != "ebook" && book_type != "physical") ||
                    !parse_quantity(quantity_input, quantity)) {
                    render_error(res, user, "Please check that all fields are valid and within the allowed limits.");
                    return;
                }
                if (!category_exists(db, category)) {
                    render_error(res, user, "Choose a category from the list or create it first.");
                    return;
                }
                if (book_type == "ebook") quantity = 0;

                const crow::multipart::part_view cover_upload = message.get_part_by_name("cover");
                const auto& cover_disposition = cover_upload.get_header_object("Content-Disposition").params;
                const auto cover_filename_header = cover_disposition.find("filename");
                const std::string cover_filename = cover_filename_header == cover_disposition.end()
                    ? "" : std::string(cover_filename_header->second);
                const bool has_cover = !cover_filename.empty() || !cover_upload.body.empty();
                std::string cover_mime_type;
                std::string cover_extension;
                if (has_cover) {
                    cover_mime_type = std::string(cover_upload.get_header_object("Content-Type").value);
                    std::transform(cover_mime_type.begin(), cover_mime_type.end(), cover_mime_type.begin(),
                        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    if (!valid_cover_image(cover_upload.body, cover_filename, cover_mime_type, cover_extension)) {
                        render_error(res, user, "Choose a valid JPEG, PNG, or WebP cover no larger than 5 MB.");
                        return;
                    }
                }

                const crow::multipart::part_view pdf_upload = message.get_part_by_name("pdf");
                const auto& pdf_disposition = pdf_upload.get_header_object("Content-Disposition").params;
                const auto pdf_filename_header = pdf_disposition.find("filename");
                const std::string pdf_filename = pdf_filename_header == pdf_disposition.end()
                    ? "" : std::string(pdf_filename_header->second);
                const bool has_pdf = !pdf_filename.empty() || !pdf_upload.body.empty();
                if (has_pdf && book_type != "ebook") {
                    render_error(res, user, "PDF files can only be uploaded for E-Books.");
                    return;
                }
                if (has_pdf) {
                    std::string pdf_mime_type(pdf_upload.get_header_object("Content-Type").value);
                    std::transform(pdf_mime_type.begin(), pdf_mime_type.end(), pdf_mime_type.begin(),
                        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    std::string extension = pdf_filename.size() >= 4 ? pdf_filename.substr(pdf_filename.size() - 4) : "";
                    std::transform(extension.begin(), extension.end(), extension.begin(),
                        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    if (pdf_upload.body.empty() || pdf_upload.body.size() > 20 * 1024 * 1024 ||
                        extension != ".pdf" || pdf_mime_type != "application/pdf" ||
                        pdf_upload.body.size() < 5 || pdf_upload.body.substr(0, 5) != "%PDF-") {
                        render_error(res, user, "Choose a valid PDF file no larger than 20 MB.");
                        return;
                    }
                }

                const std::filesystem::path directory(pdf_directory());
                if (has_cover || has_pdf) std::filesystem::create_directories(directory);
                std::string stored_cover_name;
                if (has_cover) {
                    stored_cover_name = random_cover_filename(cover_extension);
                    cover_path = directory / stored_cover_name;
                    std::ofstream output(cover_path, std::ios::binary | std::ios::trunc);
                    if (!output) throw std::runtime_error("Unable to create cover image");
                    output.write(cover_upload.body.data(), static_cast<std::streamsize>(cover_upload.body.size()));
                    if (!output) throw std::runtime_error("Unable to write cover image");
                }
                std::string stored_pdf_name;
                if (has_pdf) {
                    stored_pdf_name = random_filename();
                    pdf_path = directory / stored_pdf_name;
                    std::ofstream output(pdf_path, std::ios::binary | std::ios::trunc);
                    if (!output) throw std::runtime_error("Unable to create PDF file");
                    output.write(pdf_upload.body.data(), static_cast<std::streamsize>(pdf_upload.body.size()));
                    if (!output) throw std::runtime_error("Unable to write PDF file");
                }

                auto conn = db.connect();
                pqxx::work txn(conn);
                pqxx::result inserted;
                if (user.role == "author") {
                    inserted = txn.exec_params(
                        "INSERT INTO books (title, author, category, description, quantity, book_type, owner_user_id) "
                        "VALUES ($1, $2, $3, $4, $5, $6, $7) RETURNING book_id",
                        title, author, category, description, quantity, book_type, user.id);
                } else {
                    inserted = txn.exec_params(
                        "INSERT INTO books (title, author, category, description, quantity, book_type) "
                        "VALUES ($1, $2, $3, $4, $5, $6) RETURNING book_id",
                        title, author, category, description, quantity, book_type);
                }
                const std::string generated_id = inserted[0]["book_id"].as<std::string>();
                if (has_cover) {
                    txn.exec_params("UPDATE books SET cover_path = $1, cover_mime_type = $2 WHERE book_id = $3",
                                    stored_cover_name, cover_mime_type, generated_id);
                }
                if (has_pdf) {
                    txn.exec_params("UPDATE books SET pdf_path = $1 WHERE book_id = $2",
                                    stored_pdf_name, generated_id);
                }
                txn.commit();
                upload_committed = true;
                res.redirect("/books?status=created&id=" + generated_id);
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                if (!upload_committed) {
                    std::error_code cleanup_error;
                    if (!cover_path.empty()) {
                        std::filesystem::remove(cover_path, cleanup_error);
                        if (cleanup_error) {
                            std::cerr << "Unable to clean up incomplete cover: "
                                      << cleanup_error.message() << '\n';
                        }
                    }
                    cleanup_error.clear();
                    if (!pdf_path.empty()) {
                        std::filesystem::remove(pdf_path, cleanup_error);
                        if (cleanup_error) {
                            std::cerr << "Unable to clean up incomplete PDF: "
                                      << cleanup_error.message() << '\n';
                        }
                    }
                }
                std::cerr << "Create book failed: " << error.what() << '\n';
                render_error(res, user, "Unable to add book. Please try again.");
            }
        });

    CROW_ROUTE(app, "/books/<string>/edit").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_manager(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = user.role == "author"
                    ? txn.exec_params("SELECT title, author, category, description, quantity, book_type FROM books "
                                      "WHERE book_id = $1 AND owner_user_id = $2", id, user.id)
                    : txn.exec_params("SELECT title, author, category, description, quantity, book_type "
                                      "FROM books WHERE book_id = $1", id);
                if (result.empty()) {
                    render_error(res, user, "Book not found.", 404);
                    return;
                }
                const auto& row = result[0];
                const std::string book_type = row["book_type"].as<std::string>();
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Edit book",
                    book_form(user, true, category_options(db, row["category"].as<std::string>()),
                              id, row["title"].as<std::string>(), row["author"].as<std::string>(),
                              book_type == "ebook" ? "0" : row["quantity"].as<std::string>(),
                              book_type, row["description"].as<std::string>()),
                    user.username, user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Edit book page failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load book.", 500);
            }
        });

    CROW_ROUTE(app, "/books/<string>/edit").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_manager(res, user)) return;
            if (req.body.size() > 25 * 1024 * 1024 + 131072) {
                render_error(res, user, "The combined cover and PDF uploads must be 25 MB or smaller.", 413);
                return;
            }

            std::filesystem::path cover_path;
            std::filesystem::path pdf_path;
            bool upload_committed = false;
            const auto cleanup_staged_uploads = [&]() {
                std::error_code cleanup_error;
                if (!cover_path.empty()) {
                    std::filesystem::remove(cover_path, cleanup_error);
                    if (cleanup_error) {
                        std::cerr << "Unable to clean up incomplete cover: "
                                  << cleanup_error.message() << '\n';
                    }
                }
                cleanup_error.clear();
                if (!pdf_path.empty()) {
                    std::filesystem::remove(pdf_path, cleanup_error);
                    if (cleanup_error) {
                        std::cerr << "Unable to clean up incomplete PDF: "
                                  << cleanup_error.message() << '\n';
                    }
                }
            };
            try {
                crow::multipart::message_view message(req);
                if (!valid_multipart_csrf(message, user)) {
                    res.code = 403;
                    res.write("Invalid request. Reload the page and try again.");
                    res.end();
                    return;
                }

                const std::string title(message.get_part_by_name("title").body);
                const std::string author(message.get_part_by_name("author").body);
                const std::string category(message.get_part_by_name("category").body);
                const std::string description(message.get_part_by_name("description").body);
                const std::string book_type(message.get_part_by_name("book_type").body);
                const std::string quantity_input(message.get_part_by_name("quantity").body);
                int quantity = 0;
                if (title.empty() || author.empty() || category.empty() || title.size() > 255 ||
                    author.size() > 255 || category.size() > 100 || description.size() > 3000 ||
                    (book_type != "ebook" && book_type != "physical") ||
                    !parse_quantity(quantity_input, quantity)) {
                    render_error(res, user, "Please check that all fields are valid and within the allowed limits.");
                    return;
                }
                if (!category_exists(db, category)) {
                    render_error(res, user, "Choose a category from the list or create it first.");
                    return;
                }
                if (book_type == "ebook") quantity = 0;

                const crow::multipart::part_view cover_upload = message.get_part_by_name("cover");
                const auto& cover_disposition =
                    cover_upload.get_header_object("Content-Disposition").params;
                const auto cover_filename_header = cover_disposition.find("filename");
                const std::string cover_filename = cover_filename_header == cover_disposition.end()
                    ? "" : std::string(cover_filename_header->second);
                const bool has_cover = !cover_filename.empty() || !cover_upload.body.empty();
                std::string cover_mime_type;
                std::string cover_extension;
                if (has_cover) {
                    cover_mime_type = std::string(cover_upload.get_header_object("Content-Type").value);
                    std::transform(cover_mime_type.begin(), cover_mime_type.end(), cover_mime_type.begin(),
                        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    if (!valid_cover_image(cover_upload.body, cover_filename,
                                           cover_mime_type, cover_extension)) {
                        render_error(res, user, "Choose a valid JPEG, PNG, or WebP cover no larger than 5 MB.");
                        return;
                    }
                }

                const crow::multipart::part_view pdf_upload = message.get_part_by_name("pdf");
                const auto& pdf_disposition = pdf_upload.get_header_object("Content-Disposition").params;
                const auto pdf_filename_header = pdf_disposition.find("filename");
                const std::string pdf_filename = pdf_filename_header == pdf_disposition.end()
                    ? "" : std::string(pdf_filename_header->second);
                const bool has_pdf = !pdf_filename.empty() || !pdf_upload.body.empty();
                if (has_pdf && book_type != "ebook") {
                    render_error(res, user, "PDF files can only be uploaded for E-Books.");
                    return;
                }
                if (has_pdf) {
                    std::string pdf_mime_type(pdf_upload.get_header_object("Content-Type").value);
                    std::transform(pdf_mime_type.begin(), pdf_mime_type.end(), pdf_mime_type.begin(),
                        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    std::string extension = pdf_filename.size() >= 4
                        ? pdf_filename.substr(pdf_filename.size() - 4) : "";
                    std::transform(extension.begin(), extension.end(), extension.begin(),
                        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    if (pdf_upload.body.empty() || pdf_upload.body.size() > 20 * 1024 * 1024 ||
                        extension != ".pdf" || pdf_mime_type != "application/pdf" ||
                        pdf_upload.body.size() < 5 || pdf_upload.body.substr(0, 5) != "%PDF-") {
                        render_error(res, user, "Choose a valid PDF file no larger than 20 MB.");
                        return;
                    }
                }

                const std::filesystem::path directory(pdf_directory());
                if (has_cover || has_pdf) std::filesystem::create_directories(directory);
                std::string stored_cover_name;
                if (has_cover) {
                    stored_cover_name = random_cover_filename(cover_extension);
                    cover_path = directory / stored_cover_name;
                    std::ofstream output(cover_path, std::ios::binary | std::ios::trunc);
                    if (!output) throw std::runtime_error("Unable to create cover image");
                    output.write(cover_upload.body.data(),
                                 static_cast<std::streamsize>(cover_upload.body.size()));
                    if (!output) throw std::runtime_error("Unable to write cover image");
                }
                std::string stored_pdf_name;
                if (has_pdf) {
                    stored_pdf_name = random_filename();
                    pdf_path = directory / stored_pdf_name;
                    std::ofstream output(pdf_path, std::ios::binary | std::ios::trunc);
                    if (!output) throw std::runtime_error("Unable to create PDF file");
                    output.write(pdf_upload.body.data(),
                                 static_cast<std::streamsize>(pdf_upload.body.size()));
                    if (!output) throw std::runtime_error("Unable to write PDF file");
                }

                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result book = user.role == "author"
                    ? txn.exec_params(
                        "SELECT cover_path, pdf_path FROM books "
                        "WHERE book_id = $1 AND owner_user_id = $2 FOR UPDATE",
                        id, user.id)
                    : txn.exec_params(
                        "SELECT cover_path, pdf_path FROM books WHERE book_id = $1 FOR UPDATE", id);
                if (book.empty()) {
                    txn.abort();
                    cleanup_staged_uploads();
                    render_error(res, user, "Book not found.", 404);
                    return;
                }

                const pqxx::result result = user.role == "author"
                    ? txn.exec_params(
                        "UPDATE books SET title = $1, author = $2, category = $3, book_type = $4, "
                        "quantity = CASE WHEN $4 = 'ebook' THEN borrowed_count ELSE $5 END, description = $8 "
                        "WHERE book_id = $6 AND owner_user_id = $7 AND "
                        "($4 = 'ebook' OR borrowed_count <= $5)",
                        title, author, category, book_type, quantity, id, user.id, description)
                    : txn.exec_params(
                        "UPDATE books SET title = $1, author = $2, category = $3, book_type = $4, "
                        "quantity = CASE WHEN $4 = 'ebook' THEN borrowed_count ELSE $5 END, description = $7 "
                        "WHERE book_id = $6 AND ($4 = 'ebook' OR borrowed_count <= $5)",
                        title, author, category, book_type, quantity, id, description);
                if (result.affected_rows() == 0) {
                    txn.abort();
                    cleanup_staged_uploads();
                    render_error(res, user, "Book not found, or total copies cannot be less than the number currently on loan.");
                    return;
                }
                if (has_cover) {
                    txn.exec_params("UPDATE books SET cover_path = $1, cover_mime_type = $2 WHERE book_id = $3",
                                    stored_cover_name, cover_mime_type, id);
                }
                if (has_pdf) {
                    txn.exec_params("UPDATE books SET pdf_path = $1 WHERE book_id = $2",
                                    stored_pdf_name, id);
                }
                txn.commit();
                upload_committed = true;

                if (has_cover && !book[0]["cover_path"].is_null()) {
                    const std::string old_name = book[0]["cover_path"].as<std::string>();
                    if (safe_cover_filename(old_name)) {
                        std::error_code cleanup_error;
                        std::filesystem::remove(directory / old_name, cleanup_error);
                        if (cleanup_error) {
                            std::cerr << "Unable to remove replaced cover: "
                                      << cleanup_error.message() << '\n';
                        }
                    }
                }
                if (has_pdf && !book[0]["pdf_path"].is_null()) {
                    const std::string old_name = book[0]["pdf_path"].as<std::string>();
                    if (safe_pdf_filename(old_name)) {
                        std::error_code cleanup_error;
                        std::filesystem::remove(directory / old_name, cleanup_error);
                        if (cleanup_error) {
                            std::cerr << "Unable to remove replaced PDF: "
                                      << cleanup_error.message() << '\n';
                        }
                    }
                }
                res.redirect("/books?status=updated");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                if (!upload_committed) cleanup_staged_uploads();
                std::cerr << "Update book failed: " << error.what() << '\n';
                render_error(res, user, "Unable to update book.");
            }
        });

    CROW_ROUTE(app, "/books/<string>/delete").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_manager(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = user.role == "author"
                    ? txn.exec_params(
                        "SELECT title FROM books WHERE book_id = $1 AND owner_user_id = $2", id, user.id)
                    : txn.exec_params("SELECT title FROM books WHERE book_id = $1", id);
                if (result.empty()) {
                    render_error(res, user, "Book not found.", 404);
                    return;
                }
                const std::string body =
                    "<div class=\"w3-card w3-white w3-round w3-padding\"><h1>Delete book</h1>"
                    "<p>Are you sure you want to delete <strong>" +
                    ui::escape_html(result[0]["title"].as<std::string>()) +
                    "</strong>? This action cannot be undone.</p>"
                    "<form method=\"POST\" action=\"/books/" + ui::escape_html(id) +
                    "/delete\" class=\"standalone-form\"><input type=\"hidden\" name=\"csrf_token\" "
                    "value=\"{{csrf_token}}\"><button class=\"w3-button w3-red w3-round\" "
                    "type=\"submit\">Delete book</button> "
                    "<a class=\"w3-button w3-light-grey w3-round\" href=\"/books\">Cancel</a></form></div>";
                res.set_header("Content-Type", "text/html; charset=utf-8");
                res.write(ui::render_authenticated_page("Delete book", body, user.username,
                                                         user.csrf_token, user.role));
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Delete book confirmation failed: " << error.what() << '\n';
                render_error(res, user, "Unable to load the delete confirmation.", 500);
            }
        });

    CROW_ROUTE(app, "/books/<string>/delete").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user, true)) return;
            if (!require_manager(res, user)) return;
            try {
                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result result = user.role == "author"
                    ? txn.exec_params("DELETE FROM books WHERE book_id = $1 AND owner_user_id = $2", id, user.id)
                    : txn.exec_params("DELETE FROM books WHERE book_id = $1", id);
                if (result.affected_rows() == 0) {
                    txn.abort();
                    render_error(res, user, "Book not found.", 404);
                    return;
                }
                txn.commit();
                res.redirect("/books?status=deleted");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "Delete book failed: " << error.what() << '\n';
                render_error(res, user, "Unable to delete book. Check whether loan history refers to it.");
            }
        });

    CROW_ROUTE(app, "/books/<string>/pdf").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_manager(res, user)) return;
            if (req.body.size() > 20 * 1024 * 1024 + 65536) {
                render_error(res, user, "The PDF must be 20 MB or smaller.", 413);
                return;
            }

            std::filesystem::path stored_path;
            bool upload_committed = false;
            try {
                crow::multipart::message_view message(req);
                if (!valid_multipart_csrf(message, user)) {
                    res.code = 403;
                    res.write("Invalid request. Reload the page and try again.");
                    res.end();
                    return;
                }
                const crow::multipart::part_view upload = message.get_part_by_name("pdf");
                const auto filename_header = upload.get_header_object("Content-Disposition").params.find("filename");
                const std::string filename = filename_header == upload.get_header_object("Content-Disposition").params.end()
                    ? "" : std::string(filename_header->second);
                std::string mime_type(upload.get_header_object("Content-Type").value);
                std::transform(mime_type.begin(), mime_type.end(), mime_type.begin(),
                    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                std::string extension = filename.size() >= 4 ? filename.substr(filename.size() - 4) : "";
                std::transform(extension.begin(), extension.end(), extension.begin(),
                    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                if (upload.body.empty() || upload.body.size() > 20 * 1024 * 1024 ||
                    extension != ".pdf" || mime_type != "application/pdf" ||
                    upload.body.size() < 5 || upload.body.substr(0, 5) != "%PDF-") {
                    render_error(res, user, "Choose a valid PDF file no larger than 20 MB.");
                    return;
                }

                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result book = user.role == "author"
                    ? txn.exec_params("SELECT pdf_path, book_type FROM books "
                                      "WHERE book_id = $1 AND owner_user_id = $2 FOR UPDATE",
                                      id, user.id)
                    : txn.exec_params("SELECT pdf_path, book_type FROM books WHERE book_id = $1 FOR UPDATE", id);
                if (book.empty()) {
                    txn.abort();
                    render_error(res, user, "Book not found.", 404);
                    return;
                }
                if (book[0]["book_type"].as<std::string>() != "ebook") {
                    txn.abort();
                    render_error(res, user, "PDF files can only be uploaded for E-Books.");
                    return;
                }

                const std::string stored_name = random_filename();
                const std::filesystem::path directory(pdf_directory());
                std::filesystem::create_directories(directory);
                stored_path = directory / stored_name;
                {
                    std::ofstream output(stored_path, std::ios::binary | std::ios::trunc);
                    if (!output) throw std::runtime_error("Unable to create PDF file");
                    output.write(upload.body.data(), static_cast<std::streamsize>(upload.body.size()));
                    if (!output) {
                        output.close();
                        std::filesystem::remove(stored_path);
                        throw std::runtime_error("Unable to write PDF file");
                    }
                }
                const pqxx::result updated = user.role == "author"
                    ? txn.exec_params("UPDATE books SET pdf_path = $1 WHERE book_id = $2 "
                                      "AND owner_user_id = $3 AND book_type = 'ebook'",
                                      stored_name, id, user.id)
                    : txn.exec_params("UPDATE books SET pdf_path = $1 WHERE book_id = $2 AND book_type = 'ebook'",
                                      stored_name, id);
                if (updated.affected_rows() != 1) {
                    txn.abort();
                    std::filesystem::remove(stored_path);
                    render_error(res, user, "Book not found.", 404);
                    return;
                }
                txn.commit();
                upload_committed = true;
                if (!book[0]["pdf_path"].is_null()) {
                    const std::string old_name = book[0]["pdf_path"].as<std::string>();
                    if (safe_pdf_filename(old_name)) {
                        std::error_code cleanup_error;
                        std::filesystem::remove(directory / old_name, cleanup_error);
                        if (cleanup_error) {
                            std::cerr << "Unable to remove replaced PDF: " << cleanup_error.message() << '\n';
                        }
                    }
                }
                res.redirect("/books?status=uploaded");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                if (!upload_committed && !stored_path.empty()) {
                    std::error_code cleanup_error;
                    std::filesystem::remove(stored_path, cleanup_error);
                    if (cleanup_error) {
                        std::cerr << "Unable to clean up incomplete PDF: " << cleanup_error.message() << '\n';
                    }
                }
                std::cerr << "PDF upload failed: " << error.what() << '\n';
                render_error(res, user, "Unable to upload this PDF.", 500);
            }
        });

    CROW_ROUTE(app, "/books/<string>/cover").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = txn.exec_params(
                    "SELECT cover_path, cover_mime_type FROM books WHERE book_id = $1", id);
                if (result.empty() || result[0]["cover_path"].is_null() ||
                    result[0]["cover_mime_type"].is_null()) {
                    res.code = 404;
                    res.end();
                    return;
                }
                const std::string filename = result[0]["cover_path"].as<std::string>();
                const std::string mime_type = result[0]["cover_mime_type"].as<std::string>();
                if (!safe_cover_filename(filename) ||
                    (mime_type != "image/jpeg" && mime_type != "image/png" && mime_type != "image/webp")) {
                    throw std::runtime_error("Stored cover image metadata is invalid");
                }
                std::ifstream input(std::filesystem::path(pdf_directory()) / filename, std::ios::binary);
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
                std::cerr << "Cover image read failed: " << error.what() << '\n';
                res.code = 500;
                res.write("Unable to load the book cover.");
                res.end();
            }
        });

    CROW_ROUTE(app, "/books/<string>/cover").methods(crow::HTTPMethod::POST)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            if (!require_manager(res, user)) return;
            if (req.body.size() > 5 * 1024 * 1024 + 65536) {
                render_error(res, user, "The cover image must be 5 MB or smaller.", 413);
                return;
            }

            std::filesystem::path stored_path;
            bool upload_committed = false;
            try {
                crow::multipart::message_view message(req);
                if (!valid_multipart_csrf(message, user)) {
                    res.code = 403;
                    res.write("Invalid request. Reload the page and try again.");
                    res.end();
                    return;
                }
                const crow::multipart::part_view upload = message.get_part_by_name("cover");
                const auto& disposition = upload.get_header_object("Content-Disposition").params;
                const auto filename_header = disposition.find("filename");
                const std::string original_name = filename_header == disposition.end()
                    ? "" : std::string(filename_header->second);
                std::string mime_type(upload.get_header_object("Content-Type").value);
                std::transform(mime_type.begin(), mime_type.end(), mime_type.begin(),
                    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                std::string extension;
                if (!valid_cover_image(upload.body, original_name, mime_type, extension)) {
                    render_error(res, user, "Choose a valid JPEG, PNG, or WebP image no larger than 5 MB.");
                    return;
                }

                auto conn = db.connect();
                pqxx::work txn(conn);
                const pqxx::result book = user.role == "author"
                    ? txn.exec_params("SELECT cover_path FROM books WHERE book_id = $1 "
                                      "AND owner_user_id = $2 FOR UPDATE", id, user.id)
                    : txn.exec_params("SELECT cover_path FROM books WHERE book_id = $1 FOR UPDATE", id);
                if (book.empty()) {
                    txn.abort();
                    render_error(res, user, "Book not found.", 404);
                    return;
                }

                const std::string stored_name = random_cover_filename(extension);
                const std::filesystem::path directory(pdf_directory());
                std::filesystem::create_directories(directory);
                stored_path = directory / stored_name;
                {
                    std::ofstream output(stored_path, std::ios::binary | std::ios::trunc);
                    if (!output) throw std::runtime_error("Unable to create cover image");
                    output.write(upload.body.data(), static_cast<std::streamsize>(upload.body.size()));
                    if (!output) throw std::runtime_error("Unable to write cover image");
                }
                const pqxx::result updated = user.role == "author"
                    ? txn.exec_params("UPDATE books SET cover_path = $1, cover_mime_type = $2 "
                                      "WHERE book_id = $3 AND owner_user_id = $4",
                                      stored_name, mime_type, id, user.id)
                    : txn.exec_params("UPDATE books SET cover_path = $1, cover_mime_type = $2 "
                                      "WHERE book_id = $3",
                                      stored_name, mime_type, id);
                if (updated.affected_rows() != 1) {
                    txn.abort();
                    std::error_code cleanup_error;
                    std::filesystem::remove(stored_path, cleanup_error);
                    if (cleanup_error) {
                        std::cerr << "Unable to clean up cover after failed database update: "
                                  << cleanup_error.message() << '\n';
                    }
                    render_error(res, user, "Book not found.", 404);
                    return;
                }
                txn.commit();
                upload_committed = true;
                if (!book[0]["cover_path"].is_null()) {
                    const std::string old_name = book[0]["cover_path"].as<std::string>();
                    if (safe_cover_filename(old_name)) {
                        std::error_code cleanup_error;
                        std::filesystem::remove(directory / old_name, cleanup_error);
                        if (cleanup_error) {
                            std::cerr << "Unable to remove replaced cover: "
                                      << cleanup_error.message() << '\n';
                        }
                    }
                }
                res.redirect("/books?status=cover_uploaded");
                res.code = 303;
                res.end();
            } catch (const std::exception& error) {
                if (!upload_committed && !stored_path.empty()) {
                    std::error_code cleanup_error;
                    std::filesystem::remove(stored_path, cleanup_error);
                    if (cleanup_error) {
                        std::cerr << "Unable to clean up incomplete cover: "
                                  << cleanup_error.message() << '\n';
                    }
                }
                std::cerr << "Cover image upload failed: " << error.what() << '\n';
                render_error(res, user, "Unable to upload the book cover.", 500);
            }
        });

    CROW_ROUTE(app, "/books/<string>/read").methods(crow::HTTPMethod::GET)(
        [&db](const crow::request& req, crow::response& res, const std::string& id) {
            auth::SessionUser user;
            if (!authorize(req, res, db, user)) return;
            try {
                auto conn = db.connect();
                pqxx::nontransaction txn(conn);
                const pqxx::result result = txn.exec_params(
                    "SELECT book_type, pdf_path FROM books WHERE book_id = $1", id);
                if (result.empty() || result[0]["book_type"].as<std::string>() != "ebook" ||
                    result[0]["pdf_path"].is_null()) {
                    render_error(res, user, "The digital edition is not available.", 404);
                    return;
                }
                const std::string stored_name = result[0]["pdf_path"].as<std::string>();
                if (!safe_pdf_filename(stored_name)) {
                    throw std::runtime_error("Stored PDF path is invalid");
                }
                std::ifstream input(std::filesystem::path(pdf_directory()) / stored_name, std::ios::binary);
                if (!input) {
                    render_error(res, user, "The digital edition could not be found.", 404);
                    return;
                }
                std::ostringstream contents;
                contents << input.rdbuf();
                res.set_header("Content-Type", "application/pdf");
                res.set_header("Content-Disposition", "inline; filename=\"book.pdf\"");
                res.set_header("X-Content-Type-Options", "nosniff");
                res.set_header("X-Frame-Options", "SAMEORIGIN");
                res.write(contents.str());
                res.end();
            } catch (const std::exception& error) {
                std::cerr << "PDF read failed: " << error.what() << '\n';
                res.code = 500;
                res.write("Unable to open the digital edition.");
                res.end();
            }
        });
}

} // namespace books
