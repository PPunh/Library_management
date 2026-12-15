cmake_minimum_required(VERSION 3.16)
project(library_management LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Crow REQUIRED)
find_package(PkgConfig REQUIRED)
find_package(OpenSSL REQUIRED)
pkg_check_modules(PQXX REQUIRED libpqxx)

add_executable(web_app
    src/main.cpp
    src/auth/auth_routes.cpp
    src/books/book_routes.cpp
    src/loans/loans_routes.cpp
    src/members/member_routes.cpp
)

target_include_directories(web_app PRIVATE
    src
    ${PQXX_INCLUDE_DIRS}
)

target_link_libraries(web_app PRIVATE
    Crow::Crow
    ${PQXX_LIBRARIES}
    OpenSSL::Crypto
)