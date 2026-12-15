--
-- PostgreSQL database dump
--

\restrict gyQ4zWvLpsg7mjAIO2f5EWkSJsNPyqtxtGxeC0YCqKbZwbLVzF311Y1mCzbDX6a

-- Dumped from database version 17.12 (Debian 17.12-1.pgdg13+1)
-- Dumped by pg_dump version 17.12 (Debian 17.12-1.pgdg13+1)

SET statement_timeout = 0;
SET lock_timeout = 0;
SET idle_in_transaction_session_timeout = 0;
SET transaction_timeout = 0;
SET client_encoding = 'UTF8';
SET standard_conforming_strings = on;
SELECT pg_catalog.set_config('search_path', '', false);
SET check_function_bodies = false;
SET xmloption = content;
SET client_min_messages = warning;
SET row_security = off;

SET default_tablespace = '';

SET default_table_access_method = heap;

--
-- Name: books; Type: TABLE; Schema: public; Owner: library_user_admin11
--

CREATE TABLE public.books (
    id integer NOT NULL,
    book_id character varying(32) NOT NULL,
    title character varying(255) NOT NULL,
    author character varying(255) NOT NULL,
    category character varying(100) NOT NULL,
    quantity integer DEFAULT 0 NOT NULL,
    borrowed_count integer DEFAULT 0 NOT NULL,
    CONSTRAINT books_borrowed_count_check CHECK ((borrowed_count >= 0)),
    CONSTRAINT books_quantity_check CHECK ((quantity >= 0))
);


ALTER TABLE public.books OWNER TO library_user_admin11;

--
-- Name: books_id_seq; Type: SEQUENCE; Schema: public; Owner: library_user_admin11
--

CREATE SEQUENCE public.books_id_seq
    AS integer
    START WITH 1
    INCREMENT BY 1
    NO MINVALUE
    NO MAXVALUE
    CACHE 1;


ALTER SEQUENCE public.books_id_seq OWNER TO library_user_admin11;

--
-- Name: books_id_seq; Type: SEQUENCE OWNED BY; Schema: public; Owner: library_user_admin11
--

ALTER SEQUENCE public.books_id_seq OWNED BY public.books.id;


--
-- Name: borrow_records; Type: TABLE; Schema: public; Owner: library_user_admin11
--

CREATE TABLE public.borrow_records (
    id integer NOT NULL,
    borrow_id character varying(32) NOT NULL,
    book_id character varying(32) NOT NULL,
    member_id character varying(32) NOT NULL,
    borrow_date date NOT NULL,
    due_date date NOT NULL,
    return_date date,
    fine numeric(12,2) DEFAULT 0 NOT NULL,
    returned boolean DEFAULT false NOT NULL
);


ALTER TABLE public.borrow_records OWNER TO library_user_admin11;

--
-- Name: borrow_records_id_seq; Type: SEQUENCE; Schema: public; Owner: library_user_admin11
--

CREATE SEQUENCE public.borrow_records_id_seq
    AS integer
    START WITH 1
    INCREMENT BY 1
    NO MINVALUE
    NO MAXVALUE
    CACHE 1;


ALTER SEQUENCE public.borrow_records_id_seq OWNER TO library_user_admin11;

--
-- Name: borrow_records_id_seq; Type: SEQUENCE OWNED BY; Schema: public; Owner: library_user_admin11
--

ALTER SEQUENCE public.borrow_records_id_seq OWNED BY public.borrow_records.id;


--
-- Name: members; Type: TABLE; Schema: public; Owner: library_user_admin11
--

CREATE TABLE public.members (
    id integer NOT NULL,
    member_id character varying(32) NOT NULL,
    name character varying(255) NOT NULL,
    member_type character varying(100) NOT NULL,
    phone character varying(50) NOT NULL
);


ALTER TABLE public.members OWNER TO library_user_admin11;

--
-- Name: members_id_seq; Type: SEQUENCE; Schema: public; Owner: library_user_admin11
--

CREATE SEQUENCE public.members_id_seq
    AS integer
    START WITH 1
    INCREMENT BY 1
    NO MINVALUE
    NO MAXVALUE
    CACHE 1;


ALTER SEQUENCE public.members_id_seq OWNER TO library_user_admin11;

--
-- Name: members_id_seq; Type: SEQUENCE OWNED BY; Schema: public; Owner: library_user_admin11
--

ALTER SEQUENCE public.members_id_seq OWNED BY public.members.id;


--
-- Name: users; Type: TABLE; Schema: public; Owner: library_user_admin11
--

CREATE TABLE public.users (
    id integer NOT NULL,
    username character varying(50) NOT NULL,
    user_id character varying(32) NOT NULL,
    name character varying(255) NOT NULL,
    last_name character varying(255) NOT NULL,
    member_type character varying(100) NOT NULL,
    phone character varying(50) NOT NULL,
    email character varying(255) NOT NULL,
    password_hash text NOT NULL,
    role character varying(50) DEFAULT 'staff'::character varying NOT NULL,
    created_at timestamp with time zone DEFAULT now() NOT NULL
);


ALTER TABLE public.users OWNER TO library_user_admin11;

--
-- Name: users_id_seq; Type: SEQUENCE; Schema: public; Owner: library_user_admin11
--

CREATE SEQUENCE public.users_id_seq
    AS integer
    START WITH 1
    INCREMENT BY 1
    NO MINVALUE
    NO MAXVALUE
    CACHE 1;


ALTER SEQUENCE public.users_id_seq OWNER TO library_user_admin11;

--
-- Name: users_id_seq; Type: SEQUENCE OWNED BY; Schema: public; Owner: library_user_admin11
--

ALTER SEQUENCE public.users_id_seq OWNED BY public.users.id;


--
-- Name: books id; Type: DEFAULT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.books ALTER COLUMN id SET DEFAULT nextval('public.books_id_seq'::regclass);


--
-- Name: borrow_records id; Type: DEFAULT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.borrow_records ALTER COLUMN id SET DEFAULT nextval('public.borrow_records_id_seq'::regclass);


--
-- Name: members id; Type: DEFAULT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.members ALTER COLUMN id SET DEFAULT nextval('public.members_id_seq'::regclass);


--
-- Name: users id; Type: DEFAULT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.users ALTER COLUMN id SET DEFAULT nextval('public.users_id_seq'::regclass);


--
-- Data for Name: books; Type: TABLE DATA; Schema: public; Owner: library_user_admin11
--

COPY public.books (id, book_id, title, author, category, quantity, borrowed_count) FROM stdin;
\.


--
-- Data for Name: borrow_records; Type: TABLE DATA; Schema: public; Owner: library_user_admin11
--

COPY public.borrow_records (id, borrow_id, book_id, member_id, borrow_date, due_date, return_date, fine, returned) FROM stdin;
\.


--
-- Data for Name: members; Type: TABLE DATA; Schema: public; Owner: library_user_admin11
--

COPY public.members (id, member_id, name, member_type, phone) FROM stdin;
\.


--
-- Data for Name: users; Type: TABLE DATA; Schema: public; Owner: library_user_admin11
--

COPY public.users (id, username, user_id, name, last_name, member_type, phone, email, password_hash, role, created_at) FROM stdin;
1	admin	admin	Library	Administrator	staff	N/A	admin@localhost	pbkdf2_sha256$210000$3c31d71281cbda50017b55ffc90c5ba9$fc51c4e8bd020c6f41b8ec7a0d9c13fdc19d620e1b86b3482cc612ea48c67139	superuser	2026-12-14 08:07:12.487299+00
\.


--
-- Name: books_id_seq; Type: SEQUENCE SET; Schema: public; Owner: library_user_admin11
--

SELECT pg_catalog.setval('public.books_id_seq', 1, false);


--
-- Name: borrow_records_id_seq; Type: SEQUENCE SET; Schema: public; Owner: library_user_admin11
--

SELECT pg_catalog.setval('public.borrow_records_id_seq', 1, false);


--
-- Name: members_id_seq; Type: SEQUENCE SET; Schema: public; Owner: library_user_admin11
--

SELECT pg_catalog.setval('public.members_id_seq', 1, false);


--
-- Name: users_id_seq; Type: SEQUENCE SET; Schema: public; Owner: library_user_admin11
--

SELECT pg_catalog.setval('public.users_id_seq', 1, true);


--
-- Name: books books_book_id_key; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.books
    ADD CONSTRAINT books_book_id_key UNIQUE (book_id);


--
-- Name: books books_pkey; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.books
    ADD CONSTRAINT books_pkey PRIMARY KEY (id);


--
-- Name: borrow_records borrow_records_borrow_id_key; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.borrow_records
    ADD CONSTRAINT borrow_records_borrow_id_key UNIQUE (borrow_id);


--
-- Name: borrow_records borrow_records_pkey; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.borrow_records
    ADD CONSTRAINT borrow_records_pkey PRIMARY KEY (id);


--
-- Name: members members_member_id_key; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.members
    ADD CONSTRAINT members_member_id_key UNIQUE (member_id);


--
-- Name: members members_pkey; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.members
    ADD CONSTRAINT members_pkey PRIMARY KEY (id);


--
-- Name: users users_email_key; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.users
    ADD CONSTRAINT users_email_key UNIQUE (email);


--
-- Name: users users_pkey; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.users
    ADD CONSTRAINT users_pkey PRIMARY KEY (id);


--
-- Name: users users_user_id_key; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.users
    ADD CONSTRAINT users_user_id_key UNIQUE (user_id);


--
-- Name: users users_username_key; Type: CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.users
    ADD CONSTRAINT users_username_key UNIQUE (username);


--
-- Name: idx_books_title; Type: INDEX; Schema: public; Owner: library_user_admin11
--

CREATE INDEX idx_books_title ON public.books USING btree (title);


--
-- Name: idx_borrow_records_active; Type: INDEX; Schema: public; Owner: library_user_admin11
--

CREATE INDEX idx_borrow_records_active ON public.borrow_records USING btree (due_date) WHERE (returned = false);


--
-- Name: idx_members_name; Type: INDEX; Schema: public; Owner: library_user_admin11
--

CREATE INDEX idx_members_name ON public.members USING btree (name);


--
-- Name: borrow_records borrow_records_book_id_fkey; Type: FK CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.borrow_records
    ADD CONSTRAINT borrow_records_book_id_fkey FOREIGN KEY (book_id) REFERENCES public.books(book_id);


--
-- Name: borrow_records borrow_records_member_id_fkey; Type: FK CONSTRAINT; Schema: public; Owner: library_user_admin11
--

ALTER TABLE ONLY public.borrow_records
    ADD CONSTRAINT borrow_records_member_id_fkey FOREIGN KEY (member_id) REFERENCES public.members(member_id);


--
-- PostgreSQL database dump complete
--

\unrestrict gyQ4zWvLpsg7mjAIO2f5EWkSJsNPyqtxtGxeC0YCqKbZwbLVzF311Y1mCzbDX6a

