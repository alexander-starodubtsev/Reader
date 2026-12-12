# ==========================================
# Project: Reader
# ==========================================

set shell := ["bash", "-cu"]

# ==========================================
# Default
# ==========================================

# Show all available commands
default:
    @just --list

# ==========================================
# Configuration
# ==========================================

# Configure Debug build
configure:
    cmake --preset debug

# Configure Release build
configure-release:
    cmake --preset release

# ==========================================
# Build
# ==========================================

# Build Debug version
build: configure
    cmake --build --preset debug --parallel

# Build Release version
build-release: configure-release
    cmake --build --preset release --parallel

# Rebuild Debug from scratch
rebuild: configure
    cmake --build --preset debug --clean-first --parallel

# Rebuild Release from scratch
rebuild-release: configure-release
    cmake --build --preset release --clean-first --parallel

# ==========================================
# Run
# ==========================================

# Build and run Debug version
run: build
    ./build/debug/src/Reader

# Build and run Release version
run-release: build-release
    ./build/release/src/Reader

# ==========================================
# Tests
# ==========================================

# Run Debug tests
test: build
    ctest --preset debug

# Run Release tests
test-release: build-release
    ctest --preset release

# ==========================================
# Code formatting
# ==========================================

# Format all C++ source files
format:
    find src include tests -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.cc' -o -name '*.cxx' \) -print0 2>/dev/null | xargs -0 clang-format -i

# Check C++ formatting
check-format:
    find src include tests -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.cc' -o -name '*.cxx' \) -print0 2>/dev/null | xargs -0 clang-format --dry-run --Werror

# cppcheck all project
cppcheck:
    cppcheck --enable=all src/ include/ tests/

# ==========================================
# Static analysis
# ==========================================

# Run clang-tidy
lint: build
    find src include tests -type f \( -name '*.cpp' -o -name '*.cc' -o -name '*.cxx' \) -print0 2>/dev/null | xargs -0 clang-tidy -p build/debug

# Automatically fix clang-tidy issues and format code
fix: build
    find src include tests -type f \( -name '*.cpp' -o -name '*.cc' -o -name '*.cxx' \) -print0 | xargs -0 -r clang-tidy -p build/debug --fix
    just format

# ==========================================
# Quality checks
# ==========================================

# Run tests and formatting checks
check: test check-format

# Run all quality checks
verify: check lint

# ==========================================
# Installation
# ==========================================

# Install Release version
install: build-release
    cmake --install build/release

# ==========================================
# Cleanup
# ==========================================

# Remove all build artifacts
clean:
    cmake -E rm -rf build

# Remove Debug build
clean-debug:
    cmake -E rm -rf build/debug

# Remove Release build
clean-release:
    cmake -E rm -rf build/release

# ==========================================
# Documentation
# ==========================================

# Generate documentation using Doxygen
doc:
    cmake -S . -B build-docs -DREADER_BUILD_DOCS=ON
    cmake --build build-docs --target docs

# ==========================================
# Help
# ==========================================

# List all available commands
list:
    @just --list

# Show recipe names
summary:
    @just --summary

# ==========================================
# Main
# ==========================================

# Build and run the project
all: run

# ==========================================
# Aliases
# ==========================================

alias g := configure
alias b := build
alias r := run
alias t := test
alias f := format
alias cf := check-format
alias c := clean
alias rb := rebuild
