# Library Management App

## Run with Docker Compose

Set the database and first-administrator credentials in the project `.env` file
without committing that file:

```dotenv
POSTGRES_DB=library
POSTGRES_USER=library
POSTGRES_PASSWORD=use-a-long-random-database-password
APP_PORT=8001
ADMIN_USERNAME=admin
ADMIN_PASSWORD=use-a-different-password-of-at-least-12-characters
ADMIN_EMAIL=admin@example.invalid
COOKIE_SECURE=false
```

Start the application from the project directory:

```sh
docker compose up --build
```

Open `http://localhost:8001`. If `ADMIN_USERNAME` and `ADMIN_PASSWORD` are set,
the app creates an initial superuser when one does not already exist. Choose a
unique, strong `ADMIN_PASSWORD` of at least 12 characters; no default
application password is provided. Sign in with `ADMIN_EMAIL`; `ADMIN_USERNAME`
is a profile handle and is not used for authentication. Existing `admin`
accounts are promoted to `superuser` for compatibility.

If no superuser exists and no bootstrap credentials are configured, the login
page displays the `/setup` URL. Create the first superuser there; setup is
closed automatically after creation.

For an HTTPS deployment behind a TLS-terminating reverse proxy, set
`COOKIE_SECURE=true`. Do not expose the app directly to the public internet
without HTTPS and appropriate network controls.

## Roles and features

- Public registration is limited to **Author** and **Member**. A Member account
  is linked to a library member record automatically. Only a Superuser can
  create additional accounts with any role, including another Superuser.
- Users sign in with their email address and password. Usernames remain profile
  handles and are used to identify accounts in management views.
- **Superuser** manages all books, members, user accounts, and loan approvals.
  **Author** has separate **My Books** and **Other Authors** catalog pages;
  Authors can browse and read books from others but manage only their own.
  Book listings are paginated at 30 items per page. **Member** can browse the
  catalog, read uploaded PDFs in the app, and request physical loans.
- Every role has a **Profile** page with account details and role-specific
  history. Members see their loan requests and borrowing history; Authors see
  books they manage; Superusers can view any user's profile and recent system
  loan activity. The app does not currently record every administrative change.
- Users can change their password from **Profile** after confirming their
  current password. Superusers can reset another account's password from
  **Users**; affected users' other active sessions are signed out. Passwords
  must be at least 12 characters.
- Every account displays an avatar (name initials until a photo is uploaded).
  Users can upload or replace their own JPEG, PNG, or WebP avatar from **Profile**
  (maximum 5 MB); Author avatars are shown beside their names in the catalog and
  book details. Superusers can see user avatars in account management.
- Book and member codes are generated automatically by database sequences;
  existing codes and records remain unchanged during migration.
- Books are classified as either **E-Book** or **Physical Book**. The catalog
  has a format filter and displays books as cards with their cover, title,
  category, and author. Each book has a detail page with its short description
  and format-specific information. Covers accept JPEG, PNG, or WebP images up
  to 5 MB.
- Categories are shared across the library. Superusers and Authors can add
  categories from **Categories**; the Add Category button opens a separate
  form page, and book forms use saved categories in a dropdown. Existing book
  categories are migrated automatically.
- Create, edit, and confirmation forms are on separate pages from management
  lists. Use the action buttons on Books, Members, Users, Categories, and Loans
  to open the corresponding form or confirmation page.
- Covers and E-Book PDFs can be selected in the book creation form or uploaded
  later from the edit page. When editing, select replacement files in the book
  form and save the book; leaving a file field empty keeps its current upload.
  Cover files are limited to 5 MB and PDF files to 20 MB. E-Books can be read
  in-app; physical copies alone can be requested for borrowing. Existing books
  that already have a PDF are migrated as E-Books.
  Physical-book details show copy availability; E-Book details provide an
  in-browser reader link when its PDF is available.
- Staff sign-in and sign-out, database-backed account lookup, expiring sessions,
  CSRF-protected forms, and PBKDF2-SHA256 password hashes.
- Search and manage books, with private PDF uploads stored in the persistent
  `library_pdfs` Docker volume (maximum 20 MB per file).
- Members can request physical loans; a Superuser must approve each request.

### Demo data

For local development, run `sh scripts/seed_demo_data.sh` from the project
directory. It adds 15 demo accounts (3 Authors and 12 Members), 15 books,
15 member records, 15 loan records, and 12 loan requests. The script is
idempotent: running it again does not add duplicate demo records. It does not
create a Superuser or delete existing data.

All demo accounts use the password `DemoLibrary123!`. Demo accounts and data
are for local development only; change or remove them before exposing an
instance to other users. Seeded books have no uploaded cover images or PDF
files, so the catalog displays its normal no-cover/upload-pending states.
  Approval checks availability and creates the loan atomically.
- Transactional check-out and return operations with inventory locking.
- A 14-day default loan period and automatic late fees of LAK 20,000 per overdue
  day, calculated when a book is returned.
- Dashboard counts for books, available copies, members, and overdue loans.

Database tables are initialized by PostgreSQL when its data volume is first
created, and new columns/tables are migrated idempotently at application
startup. Back up the database and `library_pdfs` volume before applying schema
changes or resetting a deployment.
