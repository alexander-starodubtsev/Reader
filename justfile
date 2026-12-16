# ==========================================
# Project: Reader
# ==========================================

set shell := ["bash", "-cu"]

# ==========================================
# Default
# ==========================================

default:
    @just --list

# ==========================================
# Conan
# ==========================================

# Install Debug dependencies
conan-debug:
    conan install . \
        -pr:h=default \
        -pr:b=default \
        -s:h build_type=Debug \
        -of=build/conan/debug \
        -c tools.system.package_manager:mode=install \
        -c tools.system.package_manager:sudo=True \
        --build=missing

# Install Release dependencies
conan-release:
    conan install . \
        -pr:h=default \
        -pr:b=default \
        -s:h build_type=Release \
        -of=build/conan/release \
        -c tools.system.package_manager:mode=install \
        --build=missing

# ==========================================
# Configuration
# ==========================================

# Configure Debug
[private]
configure:
    cmake --preset debug

# Configure Release
[private]
configure-release:
    cmake --preset release

# Configure RelWithDebInfo
[private]
configure-relwithdebinfo:
    cmake --preset relwithdebinfo

# Configure MinSizeRel
[private]
configure-minsizerel:
    cmake --preset minsizerel

# Configure tests
[private]
configure-tests:
    cmake --preset tests

# Configure documentation
[private]
configure-docs:
    cmake --preset docs

# Configure everything
[private]
configure-full:
    cmake --preset full

# ==========================================
# Build
# ==========================================

# Build Debug
build: configure
    cmake --build --preset debug --parallel

# Build Release
build-release: configure-release
    cmake --build --preset release --parallel

# Build RelWithDebInfo
build-relwithdebinfo: configure-relwithdebinfo
    cmake --build --preset relwithdebinfo --parallel

# Build MinSizeRel
build-minsizerel: configure-minsizerel
    cmake --build --preset minsizerel --parallel

# Build with tests
[private]
build-tests: configure-tests
    cmake --build --preset tests --parallel

# Build documentation
[private]
build-docs: configure-docs
    cmake --build --preset docs --target docs --parallel

# Build everything
[private]
build-full: configure-full
    cmake --build --preset full --parallel

# ==========================================
# Rebuild
# ==========================================

# Rebuild Debug
rebuild:
    cmake --build --preset debug --clean-first --parallel

# Rebuild Release
rebuild-release:
    cmake --build --preset release --clean-first --parallel

# ==========================================
# Run
# ==========================================

# Build and run Debug
run: build
    ./build/debug/src/Reader

# Build and run Release
run-release: build-release
    ./build/release/src/Reader

# ==========================================
# Tests
# ==========================================

# Run Debug tests
test: build-tests
    ctest --preset tests

# Run Release tests
test-release: conan-release
    cmake --preset tests-release
    cmake --build --preset tests-release --parallel
    ctest --preset tests-release

# ==========================================
# Sanitizers
# ==========================================

# AddressSanitizer
asan:
    cmake --preset asan
    cmake --build --preset asan --parallel
    ctest --preset asan

# UndefinedBehaviorSanitizer
ubsan:
    cmake --preset ubsan
    cmake --build --preset ubsan --parallel
    ctest --preset ubsan

# ThreadSanitizer
tsan:
    cmake --preset tsan
    cmake --build --preset tsan --parallel
    ctest --preset tsan

# MemorySanitizer
msan:
    cmake --preset msan
    cmake --build --preset msan --parallel
    ctest --preset msan

# ASan + UBSan
asan-ubsan:
    cmake --preset asan-ubsan
    cmake --build --preset asan-ubsan --parallel
    ctest --preset asan-ubsan

# ==========================================
# Documentation
# ==========================================

# Generate Doxygen documentation
doc: build-docs

# ==========================================
# Code Formatting
# ==========================================

# Format all C++ source files
format:
    find src include tests -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.cc' -o -name '*.cxx' \) -print0 2>/dev/null | xargs -0 -r clang-format -i

# Check C++ formatting
check-format:
    find src include tests -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.cc' -o -name '*.cxx' \) -print0 2>/dev/null | xargs -0 -r clang-format --dry-run --Werror

# ==========================================
# Static Analysis
# ==========================================

# Run cppcheck
cppcheck:
    cppcheck \
    --enable=all \
    --project=build/debug/compile_commands.json \
    --file-filter='src/*' \
    --file-filter='tests/*' \
    --file-filter='include/*' \
    --inline-suppr \
    --suppress=missingIncludeSystem \
    --suppress=preprocessorErrorDirective:external/* \
    --error-exitcode=1

# Run clang-tidy
lint: configure
    find src include tests -type f \( -name '*.cpp' -o -name '*.cc' -o -name '*.cxx' \) -print0 2>/dev/null | xargs -0 -r clang-tidy -p build/debug

# Automatically fix clang-tidy issues
fix: configure
    find src include tests -type f \( -name '*.cpp' -o -name '*.cc' -o -name '*.cxx' \) -print0 2>/dev/null | xargs -0 -r clang-tidy -p build/debug --fix
    just format

# ==========================================
# Quality Checks
# ==========================================

# Tests + formatting
check: test check-format

# All quality checks
verify: check lint cppcheck

# ==========================================
# Installation
# ==========================================

# Install Release version
install: build-release
    cmake --install build/release

# ==========================================
# sccache
# ==========================================

# Show sccache statistics
cache-stats:
    sccache --show-stats

# Clear sccache cache
cache-clear:
    sccache --stop-server
    sccache --zero-stats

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
# Code Coverage
# ==========================================

COVERAGE_DIR := "build/coverage"
COVERAGE_DATA := "build/coverage/coverage"

# Configure coverage
[private]
configure-coverage:
    cmake --preset coverage

# Build coverage configuration
[private]
build-coverage: configure-coverage
    cmake --build --preset coverage --parallel

# Run coverage tests
[private]
test-coverage: build-coverage
    find build/coverage -name '*.gcda' -delete
    ctest --preset coverage

# Capture raw coverage data
[private]
coverage-capture:
    mkdir -p {{COVERAGE_DATA}}/logs
    lcov --capture \
        --directory {{COVERAGE_DIR}} \
        --output-file {{COVERAGE_DATA}}/raw.info \
        --rc branch_coverage=1

# Extract production code
[private]
coverage-filter: coverage-capture
    lcov --extract {{COVERAGE_DATA}}/raw.info \
        "$PWD/src/*" \
        "$PWD/include/*" \
        --output-file {{COVERAGE_DATA}}/filtered.info \
        --rc branch_coverage=1

# Generate HTML report
[private]
coverage-html: coverage-filter
    genhtml {{COVERAGE_DATA}}/filtered.info \
        --output-directory {{COVERAGE_DATA}}/report \
        --branch-coverage \
        --function-coverage \
        --legend \
        --demangle-cpp \
        --dark-mode \
        --css-file cmake/coverage/gcov.css \
        --title "Reader | Code Coverage"

# Complete coverage workflow
coverage: test-coverage coverage-html

# Open HTML report
coverage-open:
    xdg-open {{COVERAGE_DATA}}/report/index.html

# Show coverage summary
coverage-summary:
    lcov --summary {{COVERAGE_DATA}}/filtered.info \
        --rc branch_coverage=1

# ==========================================
# Help
# ==========================================

list:
    @just --list

summary:
    @just --summary

# ==========================================
# Main
# ==========================================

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
alias cond := conan-debug
alias conr := conan-release
