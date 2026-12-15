BEGIN;

CREATE TEMP TABLE seed_demo_users (
    username TEXT PRIMARY KEY,
    first_name TEXT NOT NULL,
    last_name TEXT NOT NULL,
    role TEXT NOT NULL,
    phone TEXT NOT NULL,
    email TEXT NOT NULL
) ON COMMIT DROP;

INSERT INTO seed_demo_users VALUES
    ('demo_author01', 'Alex', 'Rivera', 'author', '080-555-0101', 'demo.author01@example.test'),
    ('demo_author02', 'Morgan', 'Lee', 'author', '080-555-0102', 'demo.author02@example.test'),
    ('demo_author03', 'Jamie', 'Patel', 'author', '080-555-0103', 'demo.author03@example.test'),
    ('demo_member01', 'Taylor', 'Brooks', 'member', '080-555-0201', 'demo.member01@example.test'),
    ('demo_member02', 'Casey', 'Morgan', 'member', '080-555-0202', 'demo.member02@example.test'),
    ('demo_member03', 'Jordan', 'Reed', 'member', '080-555-0203', 'demo.member03@example.test'),
    ('demo_member04', 'Riley', 'Carter', 'member', '080-555-0204', 'demo.member04@example.test'),
    ('demo_member05', 'Avery', 'Bailey', 'member', '080-555-0205', 'demo.member05@example.test'),
    ('demo_member06', 'Quinn', 'Murphy', 'member', '080-555-0206', 'demo.member06@example.test'),
    ('demo_member07', 'Skyler', 'Cooper', 'member', '080-555-0207', 'demo.member07@example.test'),
    ('demo_member08', 'Rowan', 'Foster', 'member', '080-555-0208', 'demo.member08@example.test'),
    ('demo_member09', 'Emerson', 'Perry', 'member', '080-555-0209', 'demo.member09@example.test'),
    ('demo_member10', 'Finley', 'Hayes', 'member', '080-555-0210', 'demo.member10@example.test'),
    ('demo_member11', 'Dakota', 'Price', 'member', '080-555-0211', 'demo.member11@example.test'),
    ('demo_member12', 'Parker', 'Bell', 'member', '080-555-0212', 'demo.member12@example.test');

INSERT INTO users (
    username, user_id, name, last_name, member_type, phone, email, password_hash, role
)
SELECT
    username, username, first_name, last_name, role, phone, email,
    'pbkdf2_sha256$210000$a4f5c207f8c34b919608da133c3f72e1$6e0cf57036ee283bc03cd37b903cbdb872a23c844c362fab788df0b031deca92',
    role
FROM seed_demo_users
ON CONFLICT (username) DO NOTHING;

INSERT INTO members (name, member_type, phone, account_user_id)
SELECT u.name, 'Reader', u.phone, u.id
FROM seed_demo_users s
JOIN users u ON u.username = s.username AND u.role = 'member'
WHERE NOT EXISTS (
    SELECT 1 FROM members m WHERE m.account_user_id = u.id
);

CREATE TEMP TABLE seed_demo_member_map (
    member_key TEXT PRIMARY KEY,
    member_id TEXT NOT NULL
) ON COMMIT DROP;

INSERT INTO seed_demo_member_map (member_key, member_id)
SELECT
    'member' || lpad(right(s.username, 2), 2, '0'),
    m.member_id
FROM seed_demo_users s
JOIN users u ON u.username = s.username AND u.role = 'member'
JOIN members m ON m.account_user_id = u.id;

INSERT INTO members (member_id, name, member_type, phone) VALUES
    ('MEM-DEMO-013', 'Harper Lane', 'Reader', '080-555-0213'),
    ('MEM-DEMO-014', 'Charlie Woods', 'Reader', '080-555-0214'),
    ('MEM-DEMO-015', 'Reese Kim', 'Reader', '080-555-0215')
ON CONFLICT (member_id) DO NOTHING;

INSERT INTO seed_demo_member_map VALUES
    ('member13', 'MEM-DEMO-013'),
    ('member14', 'MEM-DEMO-014'),
    ('member15', 'MEM-DEMO-015');

CREATE TEMP TABLE seed_demo_books (
    book_id TEXT PRIMARY KEY,
    title TEXT NOT NULL,
    author TEXT NOT NULL,
    category TEXT NOT NULL,
    description TEXT NOT NULL,
    quantity INTEGER NOT NULL,
    book_type TEXT NOT NULL,
    owner_username TEXT
) ON COMMIT DROP;

INSERT INTO seed_demo_books VALUES
    ('BOOK-DEMO-001', 'The Lantern Map', 'Alex Rivera', 'Adventure', 'A curious cartographer follows a lantern-lit map through a valley that changes every night.', 5, 'physical', 'demo_author01'),
    ('BOOK-DEMO-002', 'Gardens Above the City', 'Morgan Lee', 'Nature', 'A practical and hopeful guide to building thriving gardens on balconies and rooftops.', 4, 'physical', 'demo_author02'),
    ('BOOK-DEMO-003', 'A Quiet Orbit', 'Jamie Patel', 'Science Fiction', 'On a silent research station, a small crew discovers a signal hidden in the rhythms of space.', 6, 'physical', 'demo_author03'),
    ('BOOK-DEMO-004', 'The Paper Bridge', 'Alex Rivera', 'Literary Fiction', 'Two neighbors reconnect while restoring a footbridge and the stories attached to it.', 3, 'physical', 'demo_author01'),
    ('BOOK-DEMO-005', 'Small Worlds, Big Ideas', 'Morgan Lee', 'Education', 'Short activities help readers explore big scientific ideas using everyday objects.', 5, 'physical', 'demo_author02'),
    ('BOOK-DEMO-006', 'Cooking by Color', 'Jamie Patel', 'Cooking', 'Simple seasonal recipes are organized by color, flavor, and the produce in your kitchen.', 4, 'physical', 'demo_author03'),
    ('BOOK-DEMO-007', 'The Clockmaker''s Garden', 'Alex Rivera', 'Fantasy', 'A young apprentice finds that each clock in a hidden garden keeps a different memory.', 3, 'physical', 'demo_author01'),
    ('BOOK-DEMO-008', 'Everyday Data', 'Morgan Lee', 'Technology', 'An approachable introduction to reading charts, asking better questions, and spotting patterns.', 7, 'physical', 'demo_author02'),
    ('BOOK-DEMO-009', 'Notes from the Coast', 'Jamie Patel', 'Travel', 'A collection of quiet travel notes from villages, harbors, and trails along the shore.', 4, 'physical', 'demo_author03'),
    ('BOOK-DEMO-010', 'The Helpful Houseplant', 'Alex Rivera', 'Home & Garden', 'Friendly advice for choosing, caring for, and learning from common indoor plants.', 5, 'physical', 'demo_author01'),
    ('BOOK-DEMO-011', 'Signals in the Snow', 'Morgan Lee', 'Mystery', 'A mountain-town radio operator receives a message that should not exist.', 0, 'ebook', 'demo_author02'),
    ('BOOK-DEMO-012', 'A Guide to Tiny Habits', 'Jamie Patel', 'Self-Improvement', 'Small, repeatable routines offer a gentle path toward lasting everyday change.', 0, 'ebook', 'demo_author03'),
    ('BOOK-DEMO-013', 'The Last Blue Comet', 'Alex Rivera', 'Science Fiction', 'A student astronomer races to understand a comet whose path defies every prediction.', 0, 'ebook', 'demo_author01'),
    ('BOOK-DEMO-014', 'Sketchbook of Tomorrow', 'Morgan Lee', 'Art', 'Creative prompts invite readers to imagine and draw a more thoughtful future.', 0, 'ebook', 'demo_author02'),
    ('BOOK-DEMO-015', 'Letters to the Rain', 'Jamie Patel', 'Poetry', 'Brief poems find moments of comfort and wonder in ordinary rainy days.', 0, 'ebook', 'demo_author03');

INSERT INTO books (book_id, title, author, category, description, quantity, book_type, owner_user_id)
SELECT b.book_id, b.title, b.author, b.category, b.description, b.quantity, b.book_type, u.id
FROM seed_demo_books b
LEFT JOIN users u ON u.username = b.owner_username AND u.role = 'author'
ON CONFLICT (book_id) DO NOTHING;

UPDATE books existing
SET description = seed.description
FROM seed_demo_books seed
WHERE existing.book_id = seed.book_id AND existing.description = '';

CREATE TEMP TABLE seed_demo_loans (
    borrow_id TEXT PRIMARY KEY,
    book_id TEXT NOT NULL,
    member_key TEXT NOT NULL,
    days_ago INTEGER NOT NULL,
    is_returned BOOLEAN NOT NULL,
    late_days INTEGER NOT NULL DEFAULT 0
) ON COMMIT DROP;

INSERT INTO seed_demo_loans VALUES
    ('LOAN-DEMO-001', 'BOOK-DEMO-001', 'member01', 50, TRUE, 1),
    ('LOAN-DEMO-002', 'BOOK-DEMO-002', 'member02', 45, TRUE, 0),
    ('LOAN-DEMO-003', 'BOOK-DEMO-003', 'member03', 40, TRUE, 2),
    ('LOAN-DEMO-004', 'BOOK-DEMO-004', 'member04', 35, TRUE, 0),
    ('LOAN-DEMO-005', 'BOOK-DEMO-005', 'member05', 30, TRUE, 3),
    ('LOAN-DEMO-006', 'BOOK-DEMO-006', 'member06', 28, TRUE, 0),
    ('LOAN-DEMO-007', 'BOOK-DEMO-007', 'member07', 25, TRUE, 1),
    ('LOAN-DEMO-008', 'BOOK-DEMO-008', 'member08', 22, TRUE, 0),
    ('LOAN-DEMO-009', 'BOOK-DEMO-009', 'member09', 20, TRUE, 2),
    ('LOAN-DEMO-010', 'BOOK-DEMO-010', 'member10', 18, TRUE, 0),
    ('LOAN-DEMO-011', 'BOOK-DEMO-001', 'member11', 10, FALSE, 0),
    ('LOAN-DEMO-012', 'BOOK-DEMO-002', 'member12', 22, FALSE, 0),
    ('LOAN-DEMO-013', 'BOOK-DEMO-003', 'member01', 5, FALSE, 0),
    ('LOAN-DEMO-014', 'BOOK-DEMO-004', 'member02', 18, FALSE, 0),
    ('LOAN-DEMO-015', 'BOOK-DEMO-005', 'member03', 2, FALSE, 0);

INSERT INTO borrow_records (
    borrow_id, book_id, member_id, borrow_date, due_date, return_date, fine, returned
)
SELECT
    l.borrow_id, l.book_id, m.member_id,
    CURRENT_DATE - l.days_ago,
    CURRENT_DATE - l.days_ago + 14,
    CASE WHEN l.is_returned
        THEN CURRENT_DATE - l.days_ago + 14 + l.late_days
        ELSE NULL
    END,
    l.late_days * 20000,
    l.is_returned
FROM seed_demo_loans l
JOIN seed_demo_member_map m ON m.member_key = l.member_key
ON CONFLICT (borrow_id) DO NOTHING;

UPDATE books b
SET borrowed_count = (
    SELECT count(*)::INTEGER
    FROM borrow_records r
    WHERE r.book_id = b.book_id AND r.returned = FALSE
)
WHERE b.book_id LIKE 'BOOK-DEMO-%';

CREATE TEMP TABLE seed_demo_requests (
    request_id TEXT PRIMARY KEY,
    book_id TEXT NOT NULL,
    member_key TEXT NOT NULL,
    username TEXT NOT NULL,
    days_ago INTEGER NOT NULL,
    status TEXT NOT NULL
) ON COMMIT DROP;

INSERT INTO seed_demo_requests VALUES
    ('REQUEST-DEMO-001', 'BOOK-DEMO-006', 'member01', 'demo_member01', 1, 'pending'),
    ('REQUEST-DEMO-002', 'BOOK-DEMO-007', 'member02', 'demo_member02', 2, 'pending'),
    ('REQUEST-DEMO-003', 'BOOK-DEMO-008', 'member03', 'demo_member03', 3, 'pending'),
    ('REQUEST-DEMO-004', 'BOOK-DEMO-009', 'member04', 'demo_member04', 4, 'pending'),
    ('REQUEST-DEMO-005', 'BOOK-DEMO-010', 'member05', 'demo_member05', 5, 'pending'),
    ('REQUEST-DEMO-006', 'BOOK-DEMO-001', 'member06', 'demo_member06', 6, 'pending'),
    ('REQUEST-DEMO-007', 'BOOK-DEMO-002', 'member07', 'demo_member07', 7, 'pending'),
    ('REQUEST-DEMO-008', 'BOOK-DEMO-003', 'member08', 'demo_member08', 8, 'pending'),
    ('REQUEST-DEMO-009', 'BOOK-DEMO-004', 'member09', 'demo_member09', 9, 'pending'),
    ('REQUEST-DEMO-010', 'BOOK-DEMO-005', 'member10', 'demo_member10', 10, 'pending'),
    ('REQUEST-DEMO-011', 'BOOK-DEMO-006', 'member11', 'demo_member11', 12, 'rejected'),
    ('REQUEST-DEMO-012', 'BOOK-DEMO-007', 'member12', 'demo_member12', 14, 'rejected');

INSERT INTO loan_requests (
    request_id, book_id, member_id, user_id, request_date, status, processed_by, processed_at
)
SELECT
    r.request_id, r.book_id, m.member_id, u.id,
    NOW() - make_interval(days => r.days_ago),
    r.status,
    CASE WHEN r.status = 'rejected' THEN (
        SELECT id FROM users WHERE role = 'superuser' ORDER BY id LIMIT 1
    ) ELSE NULL END,
    CASE WHEN r.status = 'rejected' THEN NOW() - make_interval(days => r.days_ago - 1)
        ELSE NULL END
FROM seed_demo_requests r
JOIN seed_demo_member_map m ON m.member_key = r.member_key
JOIN users u ON u.username = r.username AND u.role = 'member'
ON CONFLICT (request_id) DO NOTHING;

COMMIT;
