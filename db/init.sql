CREATE SEQUENCE IF NOT EXISTS books_book_id_seq;
CREATE SEQUENCE IF NOT EXISTS members_member_id_seq;

CREATE TABLE IF NOT EXISTS users (
    id SERIAL PRIMARY KEY,
    username VARCHAR(50) UNIQUE NOT NULL,
    user_id VARCHAR(32) UNIQUE NOT NULL,
    name VARCHAR(255) NOT NULL,
    last_name VARCHAR(255) NOT NULL,
    member_type VARCHAR(100) NOT NULL,
    phone VARCHAR(50) NOT NULL,
    email VARCHAR(255) UNIQUE NOT NULL,
    password_hash TEXT NOT NULL,
    role VARCHAR(50) NOT NULL DEFAULT 'staff',
    avatar_path TEXT,
    avatar_mime_type VARCHAR(32),
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE TABLE IF NOT EXISTS categories (
    category_id BIGSERIAL PRIMARY KEY,
    name VARCHAR(100) NOT NULL,
    created_by INT REFERENCES users(id) ON DELETE SET NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE UNIQUE INDEX IF NOT EXISTS idx_categories_name_ci ON categories (lower(name));

CREATE TABLE IF NOT EXISTS books (
    id SERIAL PRIMARY KEY,
    book_id VARCHAR(32) UNIQUE NOT NULL
        DEFAULT ('BOOK-' || lpad(nextval('books_book_id_seq')::text, 6, '0')),
    title VARCHAR(255) NOT NULL,
    author VARCHAR(255) NOT NULL,
    category VARCHAR(100) NOT NULL,
    description TEXT NOT NULL DEFAULT '',
    quantity INT NOT NULL DEFAULT 0 CHECK (quantity >= 0),
    borrowed_count INT NOT NULL DEFAULT 0 CHECK (borrowed_count >= 0),
    book_type VARCHAR(16) NOT NULL DEFAULT 'physical'
        CHECK (book_type IN ('ebook', 'physical')),
    owner_user_id INT REFERENCES users(id) ON DELETE SET NULL,
    pdf_path TEXT,
    cover_path TEXT,
    cover_mime_type VARCHAR(32)
);

CREATE TABLE IF NOT EXISTS members (
    id SERIAL PRIMARY KEY,
    member_id VARCHAR(32) UNIQUE NOT NULL
        DEFAULT ('MEM-' || lpad(nextval('members_member_id_seq')::text, 6, '0')),
    name VARCHAR(255) NOT NULL,
    member_type VARCHAR(100) NOT NULL,
    phone VARCHAR(50) NOT NULL,
    account_user_id INT REFERENCES users(id) ON DELETE SET NULL
);

CREATE TABLE IF NOT EXISTS borrow_records (
    id SERIAL PRIMARY KEY,
    borrow_id VARCHAR(32) UNIQUE NOT NULL,
    book_id VARCHAR(32) NOT NULL REFERENCES books(book_id),
    member_id VARCHAR(32) NOT NULL REFERENCES members(member_id),
    borrow_date DATE NOT NULL,
    due_date DATE NOT NULL,
    return_date DATE,
    fine NUMERIC(12, 2) NOT NULL DEFAULT 0,
    returned BOOLEAN NOT NULL DEFAULT FALSE
);

CREATE TABLE IF NOT EXISTS loan_requests (
    id SERIAL PRIMARY KEY,
    request_id VARCHAR(32) UNIQUE NOT NULL,
    book_id VARCHAR(32) NOT NULL REFERENCES books(book_id),
    member_id VARCHAR(32) NOT NULL REFERENCES members(member_id),
    user_id INT NOT NULL REFERENCES users(id),
    request_date TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    status VARCHAR(16) NOT NULL DEFAULT 'pending'
        CHECK (status IN ('pending', 'approved', 'rejected')),
    processed_by INT REFERENCES users(id) ON DELETE SET NULL,
    processed_at TIMESTAMPTZ,
    borrow_id VARCHAR(32) REFERENCES borrow_records(borrow_id)
);

CREATE INDEX IF NOT EXISTS idx_books_title ON books (title);
CREATE INDEX IF NOT EXISTS idx_books_owner ON books (owner_user_id);
CREATE INDEX IF NOT EXISTS idx_members_name ON members (name);
CREATE INDEX IF NOT EXISTS idx_borrow_records_active ON borrow_records (due_date)
    WHERE returned = FALSE;
CREATE INDEX IF NOT EXISTS idx_loan_requests_status_date ON loan_requests (status, request_date);