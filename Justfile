export RUST_LOG := "info"

default:
    just --list

flash:
    cd firmware && cargo run

sim:
    cargo run -p sim

dev-sim:
    watchexec --restart --watch sim --watch common --watch ui --exts rs,toml -- cargo run -p sim

server:
    cargo run -p server

dev-server:
    watchexec --restart --watch server --watch common --exts rs,toml,html,css -- cargo run -p server --features livereload

build-firmware:
    cd firmware && cargo build

build-server:
    cargo build -p server

build:
    cargo build --workspace
