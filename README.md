# Library Management System

A web application for managing books, members, user accounts, loans, returns,
and loan requests. It supports both E-Books and Physical Books, with access
controlled by user role.

## Table of Contents

- [Features](#features)
- [Technology Stack](#technology-stack)
- [Getting Started with Docker Compose](#getting-started-with-docker-compose)
- [Environment Variables](#environment-variables)
- [Roles and Permissions](#roles-and-permissions)
- [Using the Application](#using-the-application)
- [Demo Data](#demo-data)
- [Data Persistence and Backups](#data-persistence-and-backups)
- [Operations](#operations)
- [Project Structure](#project-structure)
- [Development and Build](#development-and-build)
- [Security](#security)
- [Troubleshooting](#troubleshooting)

## Features

- Registration and sign-in with Superuser, Author, and Member roles
- Role-based management of books, categories, members, user accounts, and loan
  requests
- Automatically generated book and member IDs
- E-Book and Physical Book formats
- Search and format filters, card-based catalog, and pagination with 30 books
  per page
- Book covers and PDF uploads, with in-app E-Book reading
- Physical-book requests that Superusers can approve or reject
- Loan and return records, plus user-specific history
- User profiles with account details, history, and avatars
- Self-service password changes and Superuser password resets
- Late fees of LAK 20,000 per overdue day, calculated when a book is returned

## Technology Stack

- C++17
- Crow Web Framework
- PostgreSQL 17
- libpqxx for PostgreSQL connectivity
- OpenSSL for password hashing and secure random generation
- Docker and Docker Compose for building and running the application
- Redis 7 is configured as a service in Docker Compose

## Getting Started with Docker Compose

### Prerequisites

- Docker Engine
- Docker Compose plugin (`docker compose`)

### 1. Configure the environment

Create a `.env` file in the project root using the following as a starting
point. Replace the example passwords with unique, strong passwords before
using the application:

```dotenv
POSTGRES_DB=library
POSTGRES_USER=library
POSTGRES_PASSWORD=replace-with-a-unique-database-password

APP_PORT=8001

ADMIN_USERNAME=admin
ADMIN_PASSWORD=replace-with-a-unique-password-at-least-12-characters
ADMIN_EMAIL=admin@example.invalid

COOKIE_SECURE=false
```

Do not commit `.env` or real passwords to Git. Do not reuse the database
password as the Superuser password.

### 2. Build and start the application

Run this command from the project root:

```sh
docker compose up -d --build
```

Check the service status:

```sh
docker compose ps
```

Open `http://localhost:8001`, or use the port configured in `APP_PORT`.

To follow the application logs:

```sh
docker compose logs -f app
```

When `ADMIN_USERNAME` and `ADMIN_PASSWORD` are configured, the application
creates an initial Superuser if the database does not already contain one.
If bootstrap credentials are not configured and no Superuser exists, the login
page links to `/setup`, where the first account can be created. Environment
bootstrap settings do not change the password of an account that already
exists. Sign in with the account's email address; usernames remain profile
handles and are not used to authenticate.

## Environment Variables

| Variable | Required | Default / Description |
|---|---:|---|
| `POSTGRES_DB` | Yes | PostgreSQL database name |
| `POSTGRES_USER` | Yes | PostgreSQL database user |
| `POSTGRES_PASSWORD` | Yes | PostgreSQL database password |
| `APP_PORT` | No | Web port; Docker Compose uses `8001` if not set |
| `ADMIN_USERNAME` | No | Initial Superuser profile username; set it together with `ADMIN_PASSWORD` |
| `ADMIN_PASSWORD` | No | Initial Superuser password; must be at least 12 characters |
| `ADMIN_EMAIL` | No | Initial Superuser sign-in email; defaults to `admin@localhost` |
| `COOKIE_SECURE` | No | Set to `true` behind an HTTPS reverse proxy; use `false` for local development |

Compose configures the app's database and Redis connections on the internal
network. When running the executable outside Docker, configure `DB_HOST`,
`DB_PORT`, `DB_NAME`, `DB_USER`, and `DB_PASSWORD` as well.

## Roles and Permissions

| Role | Main permissions |
|---|---|
| **Superuser** | Manage all books, members, user accounts, and categories; review and approve or reject loan requests; record checkouts and returns; view user profiles |
| **Author** | Create and manage their own books; add categories; browse books by other Authors and read E-Books when their files are available |
| **Member** | Search and view books; read available E-Books; request Physical Books; view their own requests and loan history |

Public registration is limited to Authors and Members. A new Member account is
automatically linked to a library member record. Additional Superuser accounts
must be created by an authorized Superuser.

Authors have separate **My Books** and **Other Authors** catalog pages. They
can view books by other Authors and read available E-Books, but the edit and
delete controls are not shown for books they do not own. The server also
enforces ownership on book-management routes.

## Using the Application

### Accounts and profiles

1. Visit `/register` to register as an Author or Member. Each account has a
   username shown on its profile and a unique email address used to sign in.
2. Sign in at `/login` with your email address and password.
3. Open **Profile** to view account details and role-specific history.
4. Change your password from Profile by confirming your current password. New
   passwords must contain at least 12 characters.
5. Superusers can reset another user's password from **Users**. Resetting a
   password signs that account out of its other active sessions.
6. Users can upload or replace their own avatar from Profile. Until an avatar
   is uploaded, the application displays initials derived from the user's name.

Passwords are stored as PBKDF2-SHA256 hashes, not as plain text.

### Books and categories

- Superusers and Authors can create categories from **Categories** and select
  saved categories from the book form's dropdown.
- Book IDs are generated by the database; users do not need to enter them.
- Choose E-Book or Physical Book when creating or editing a book.
- Book covers: JPEG, PNG, or WebP, up to 5 MB.
- User avatars: JPEG, PNG, or WebP, up to 5 MB.
- E-Book files: PDF, up to 20 MB.
- Covers and PDFs can be added or replaced from the book edit page. Leaving a
  file field empty keeps its current file.
- E-Books can be read in the application after a PDF is uploaded.
- Physical-book details show the number of copies available to borrow.

### Loans and returns

- Members can request Physical Books only.
- Superusers review requests on the **Loans** page and can approve or reject
  them.
- Approval checks copy availability before creating a loan.
- The default loan period is 14 days.
- When a return is recorded, the application calculates the fine based on the
  number of days past the due date at **LAK 20,000 per day**. Fine amounts are
  displayed as whole numbers with thousands separators.
- Fines already stored in the database are historical values. Changing the
  rate in the code does not automatically recalculate existing records.

### Dashboard and management pages

Staff dashboards show totals for books, available copies, members, and overdue
loans. Members see shortcuts to the catalog and their own loan requests.

Lists and forms are on separate pages. Use the action buttons on a list to open
the relevant create, edit, or delete-confirmation page.

## Demo Data

For local development, run:

```sh
sh scripts/seed_demo_data.sh
```

The script adds 15 demo accounts (3 Authors and 12 Members), 15 books, 15
member records, 15 loan records, and 12 loan requests. It does not create a
Superuser or delete existing data. The script is idempotent and does not add
duplicate demo records when run again.

Demo accounts use the password `DemoLibrary123!`. Sign in with each account's
email address, for example `demo.author01@example.test` for `demo_author01`.
Demo accounts and data are for local development only; change or remove them
before making an instance available to real users. Demo books do not include
PDF files or cover images.

## Data Persistence and Backups

Docker Compose uses named volumes to persist data:

- `pgdata` — PostgreSQL database
- `library_pdfs` — PDF files, book covers, and avatars in `/data/pdfs`
- `redisdata` — Redis data

`docker compose down` stops and removes containers but keeps the volumes, so
data remains when the application is started again. The following command
also deletes the volumes, including the database and uploaded files:

```sh
docker compose down -v
```

Use caution: deleting the volumes permanently removes their data.

`db/init.sql` initializes a newly created database volume. The application
also applies required schema migrations at startup. Back up both the database
and the `library_pdfs` volume before resetting a deployment or changing the
schema.

## Operations

```sh
# Start the application or rebuild its image
docker compose up -d --build

# Check container status
docker compose ps

# Follow application logs
docker compose logs -f app

# Follow database logs
docker compose logs -f db

# Stop containers while preserving data
docker compose down

# Load demo data
sh scripts/seed_demo_data.sh
```

## Project Structure

```text
.
├── app/
│   ├── src/
│   │   ├── auth/       # Login, registration, profiles, passwords, and user routes
│   │   ├── books/      # Books, categories, uploads, and catalog
│   │   ├── loans/      # Loan requests, checkout, return, and fines
│   │   ├── members/    # Member management
│   │   ├── config/     # Environment configuration
│   │   ├── db/         # PostgreSQL connection pool
│   │   └── ui/         # Layout and UI helpers
│   ├── templates/      # HTML templates
│   └── static/         # CSS and static assets
├── db/
│   ├── init.sql        # Schema for a new database
│   └── seed_demo.sql   # Demo data
├── docs/
│   └── setup.md        # Additional setup documentation
├── scripts/
│   └── seed_demo_data.sh
├── CMakeLists.txt
├── Dockerfile
└── docker-compose.yml
```

## Development and Build

Docker Compose is the recommended build method because the Dockerfile installs
the dependencies and Crow before compiling the application:

```sh
docker compose build app
```

The project uses C++17, Crow, libpqxx, and OpenSSL. To build outside Docker,
install the required dependencies and Crow's CMake package first, then run:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

## Security

- Use unique passwords of at least 12 characters.
- Keep `.env` local and never commit it to the repository.
- Set `COOKIE_SECURE=true` when serving the application over HTTPS behind a
  reverse proxy.
- Do not expose PostgreSQL or Redis ports to the public internet unless
  required and properly secured.
- Do not use demo accounts or demo data in production.
- Back up the database and uploaded files before making changes or migrating
  the application.

## Troubleshooting

### The application is not reachable

Check that the services are running and inspect their logs:

```sh
docker compose ps
docker compose logs --tail=100 app
docker compose logs --tail=100 db
```

Check `APP_PORT` and whether another program is already using that port. If
necessary, change `APP_PORT` in `.env` and restart the app.

### The app fails to start because of environment configuration

Make sure `POSTGRES_DB`, `POSTGRES_USER`, and `POSTGRES_PASSWORD` are set. If
`ADMIN_USERNAME` is set, `ADMIN_PASSWORD` must also be set and must contain at
least 12 characters.

### Changing `ADMIN_PASSWORD` does not change an existing account's password

`ADMIN_PASSWORD` is only used to create the initial Superuser when one does not
already exist. If the account already exists, change its password from Profile
or have a Superuser reset it from **Users**. Do not delete the database to
change a password, as that can erase all application data.

### Data disappeared after restarting the application

Check whether `docker compose down -v` was used; it removes the named volumes.
Running `docker compose down` without `-v` preserves the database and uploaded
files.

### Demo data is missing

Demo data is not loaded automatically. Run `sh scripts/seed_demo_data.sh` from
the project root after the database service is running.

For additional setup details, see [docs/setup.md](docs/setup.md).
