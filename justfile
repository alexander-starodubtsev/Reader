# ==========================================
# Project: Reader
# ==========================================

# Default command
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
    cmake --build --preset debug

# Build Release version
build-release: configure-release
    cmake --build --preset release

# Rebuild Debug from scratch
rebuild:
    cmake --build --preset debug --clean-first

# Rebuild Release from scratch
rebuild-release:
    cmake --build --preset release --clean-first

# ==========================================
# Run
# ==========================================

# Build and run Debug version
run: build
    cmake --build --preset debug --target run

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

# Format all source files
format: configure
    cmake --build --preset debug --target format

# Check source formatting
check-format: configure
    cmake --build --preset debug --target check-format

# ==========================================
# Static analysis
# ==========================================

# Run clang-tidy
lint: build
    cmake --build --preset debug --target lint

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

# Clean Debug and Release build artifacts
clean:
    cmake --build --preset debug --target clean
    cmake --build --preset release --target clean

# Remove entire build directory
clean-all:
    cmake -E rm -rf build

# ==========================================
# Help
# ==========================================

# List all available commands
list:
    @just --list

# Show detailed command information
help:
    @just --summary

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

# ==========================================
# Main
# ==========================================

# Build and run the project
all: run
