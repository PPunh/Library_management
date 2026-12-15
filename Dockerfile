# --- Stage 1: Build ---
FROM debian:bookworm-slim AS builder
LABEL maintainer="Bounpunh, LOYSURYYA.PPunh@gmail.com"

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    cmake \
    git \
    ca-certificates \
    libasio-dev \
    libpqxx-dev \
    libssl-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /build

# Get Crow and install headers/cmake config
RUN git clone --depth 1 https://github.com/CrowCpp/Crow.git /tmp/Crow \
    && cmake -S /tmp/Crow -B /tmp/Crow/build \
       -DCROW_BUILD_EXAMPLES=OFF \
       -DCROW_BUILD_TESTS=OFF \
    && cmake --build /tmp/Crow/build -j"$(nproc)" \
    && cmake --install /tmp/Crow/build \
    && rm -rf /tmp/Crow

COPY CMakeLists.txt .
COPY app/src/ ./src/

RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build -j"$(nproc)"

# --- Stage 2: Runtime ---
FROM debian:bookworm-slim AS runtime

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    libpqxx-7.10 \
    libpq5 \
    libssl3 \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/* || \
    (apt-get update && apt-get install -y --no-install-recommends \
    libpqxx-6.4 \
    libpq5 \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*)

WORKDIR /app

RUN mkdir -p /data/pdfs

COPY --from=builder /build/build/web_app /app/web_app
COPY app/templates/ /app/templates/
COPY app/static/ /app/static/

EXPOSE 8080

CMD ["/app/web_app"]