# syntax=docker/dockerfile:1
FROM rust:1-bookworm AS build
WORKDIR /src
COPY . .
RUN --mount=type=cache,target=/usr/local/cargo/registry \
    --mount=type=cache,target=/usr/local/cargo/git \
    --mount=type=cache,target=/src/target \
    cargo build --profile docker -p server \
 && cp target/docker/server /server

FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates \
 && rm -rf /var/lib/apt/lists/*
COPY --from=build /server /usr/local/bin/server
COPY server/static /src/server/static
ENV STATE_DIRECTORY=/data
VOLUME /data
EXPOSE 3030
ENTRYPOINT ["server"]
