#pragma once

#include <fstream>
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace ui {

inline std::string escape_html(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&':  out += "&amp;"; break;
            case '<':  out += "&lt;"; break;
            case '>':  out += "&gt;"; break;
            case '"':  out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default:   out += c; break;
        }
    }
    return out;
}

inline std::string intcomma(long long value) {
    std::string formatted = std::to_string(value);
    const std::size_t first_digit = !formatted.empty() && formatted.front() == '-' ? 1 : 0;
    for (std::size_t pos = formatted.size(); pos > first_digit + 3; pos -= 3) {
        formatted.insert(pos - 3, ",");
    }
    return formatted;
}

inline std::string user_avatar(const std::string& name, const std::string& image_url,
                              const std::string& extra_class = "") {
    std::string initials;
    for (size_t pos = 0; pos < name.size() && initials.size() < 2;) {
        while (pos < name.size() && std::isspace(static_cast<unsigned char>(name[pos]))) ++pos;
        if (pos == name.size()) break;
        const unsigned char lead = static_cast<unsigned char>(name[pos]);
        const size_t width = (lead & 0x80) == 0 ? 1 : (lead & 0xE0) == 0xC0 ? 2 :
                             (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 1;
        initials += name.substr(pos, std::min(width, name.size() - pos));
        while (pos < name.size() && !std::isspace(static_cast<unsigned char>(name[pos]))) ++pos;
    }

    const std::string classes = "user-avatar " + extra_class;
    if (!image_url.empty()) {
        return "<img class=\"" + escape_html(classes) + "\" src=\"" + escape_html(image_url) +
               "\" alt=\"Avatar of " + escape_html(name) + "\" loading=\"lazy\">";
    }
    return "<span class=\"" + escape_html(classes) +
           " avatar-placeholder\" role=\"img\" aria-label=\"Avatar of " +
           escape_html(name) + "\">" + escape_html(initials.empty() ? "?" : initials) + "</span>";
}

inline std::string load_file(const std::string& path) {
    std::ifstream ifs(path, std::ios::in | std::ios::binary);
    if (!ifs) {
        throw std::runtime_error("Cannot open template file: " + path);
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

inline std::string replace_all(std::string text,
                               const std::string& key,
                               const std::string& value) {
    const std::string token = "{{" + key + "}}";
    size_t pos = 0;
    while ((pos = text.find(token, pos)) != std::string::npos) {
        text.replace(pos, token.size(), value);
        pos += value.size();
    }
    return text;
}

inline std::string render_template(const std::string& template_path,
                                  const std::unordered_map<std::string, std::string>& vars) {
    std::string html = load_file(template_path);
    for (const auto& [k, v] : vars) {
        html = replace_all(html, k, v);
    }
    return html;
}

inline std::string render_page(const std::string& title,
                               const std::string& body_html,
                               const std::string& current_user = "",
                               const std::string& templates_dir = "templates",
                               const std::string& csrf_token = "",
                               const std::string& role = "") {
    std::string nav_right;
    if (!current_user.empty()) {
        std::string links;
        if (role == "author") {
            links = "<a href=\"/books?scope=mine\" class=\"nav-link\">My Books</a>"
                    "<a href=\"/books?scope=others\" class=\"nav-link\">Other Authors</a>"
                    "<a href=\"/categories\" class=\"nav-link\">Categories</a>";
        } else if (role == "superuser") {
            links = "<a href=\"/books\" class=\"nav-link\">Books</a>";
            links += "<a href=\"/members\" class=\"nav-link\">Members</a>"
                     "<a href=\"/loans\" class=\"nav-link\">Loans</a>"
                     "<a href=\"/categories\" class=\"nav-link\">Categories</a>"
                     "<a href=\"/users\" class=\"nav-link\">Users</a>";
        } else if (role == "member") {
            links = "<a href=\"/books\" class=\"nav-link\">Books</a>";
            links += "<a href=\"/loans\" class=\"nav-link\">My requests</a>";
        }
        links += "<a href=\"/profile\" class=\"nav-link\">Profile</a>";
        nav_right =
            "<nav class=\"primary-nav\" aria-label=\"Primary navigation\">" + links + "</nav>"
            "<div class=\"account-area\"><span class=\"account-name\">" + escape_html(current_user) +
            "</span><form method=\"POST\" action=\"/logout\" class=\"logout-form\">"
            "<input type=\"hidden\" name=\"csrf_token\" value=\"" + escape_html(csrf_token) +
            "\"><button class=\"logout-button\" type=\"submit\">Log out</button></form></div>";
    }

    return render_template(templates_dir + "/base.html", {
        {"title", escape_html(title)},
        {"nav_right", nav_right},
        {"content", body_html}
    });
}

inline std::string render_authenticated_page(const std::string& title,
                                             const std::string& body_html,
                                             const std::string& username,
                                             const std::string& csrf_token,
                                             const std::string& role = "") {
    std::string page = render_page(title, body_html, username, "templates", csrf_token, role);
    const std::string marker = "{{csrf_token}}";
    size_t pos = 0;
    while ((pos = page.find(marker, pos)) != std::string::npos) {
        page.replace(pos, marker.size(), escape_html(csrf_token));
        pos += csrf_token.size();
    }
    return page;
}

} // namespace ui