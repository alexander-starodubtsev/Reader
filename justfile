# ==========================================
# Project: Reader
# ==========================================

# Cross-platform defaults: no bash-specific shell, no find/xargs/PWD.
# Recipes use CMake/Just built-ins so they work on Linux, macOS and Windows.

exe_suffix := if os() == "windows" { ".exe" } else { "" }
path_sep := if os() == "windows" { "\\" } else { "/" }
debug_binary := "build" + path_sep + "debug" + path_sep + "tools" + path_sep + "reader_demo" + exe_suffix
release_binary := "build" + path_sep + "release" + path_sep + "tools" + path_sep + "reader_demo" + exe_suffix
capi_ext := if os() == "windows" { "dll" } else if os() == "macos" { "dylib" } else { "so" }
capi_lib := "build" + path_sep + "tests" + path_sep + "src" + path_sep + "Capi" + path_sep + "libreader_capi." + capi_ext
model_path := env_var_or_default("READER_MODEL_PATH", justfile_directory() + path_sep + "external" + path_sep + "whisper.cpp" + path_sep + "models" + path_sep + "ggml-tiny.bin")
flutter_bin := env_var_or_default("FLUTTER_BIN", "flutter")
device := env_var_or_default("READER_DEVICE", "linux")
conan_system_flags := if os() == "windows" { "" } else { "-c tools.system.package_manager:mode=install -c tools.system.package_manager:sudo=True" }
open_cmd := if os() == "windows" { "start" } else if os() == "macos" { "open" } else { "xdg-open" }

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
    conan install . -pr:h=default -pr:b=default -s:h build_type=Debug -of=build/conan/debug {{conan_system_flags}} --build=missing

# Install Release dependencies
conan-release:
    conan install . -pr:h=default -pr:b=default -s:h build_type=Release -of=build/conan/release {{conan_system_flags}} --build=missing

# ==========================================
# Configuration
# ==========================================

# Configure Debug
[private]
configure:
    cmake --preset debug -Wno-dev

# Configure Release
[private]
configure-release:
    cmake --preset release -Wno-dev

# Configure RelWithDebInfo
[private]
configure-relwithdebinfo:
    cmake --preset relwithdebinfo -Wno-dev

# Configure MinSizeRel
[private]
configure-minsizerel:
    cmake --preset minsizerel -Wno-dev

# Configure tests
[private]
configure-tests:
    cmake --preset tests -Wno-dev

# Configure Release tests
[private]
configure-tests-release:
    cmake --preset tests-release -Wno-dev

# Configure documentation
[private]
configure-docs:
    cmake --preset docs -Wno-dev

# Configure everything
[private]
configure-full:
    cmake --preset full -Wno-dev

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

# Build Release with tests
[private]
build-tests-release: configure-tests-release
    cmake --build --preset tests-release --parallel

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
rebuild: configure
    cmake --build --preset debug --clean-first --parallel

# Rebuild Release
rebuild-release: configure-release
    cmake --build --preset release --clean-first --parallel

# ==========================================
# Run
# ==========================================

# Build and run the CLI demo (Debug)
demo *args: build
    {{debug_binary}} {{args}}

# Build and run the CLI demo (Release)
demo-release *args: build-release
    {{release_binary}} {{args}}

# Build only the C API shared library used by the Flutter client
[private]
build-capi: configure-tests
    cmake --build --preset tests --target reader_capi --parallel

# Build the C API and run the Flutter desktop app
gui: build-capi
    cd reader_ui && PATH="/home/alex/development/flutter/bin:$PATH" READER_CAPI_LIB="{{justfile_directory()}}/{{capi_lib}}" READER_MODEL_PATH="{{model_path}}" {{flutter_bin}} pub get && PATH="/home/alex/development/flutter/bin:$PATH" READER_CAPI_LIB="{{justfile_directory()}}/{{capi_lib}}" READER_MODEL_PATH="{{model_path}}" {{flutter_bin}} run -d {{device}}

# Build the C API and run Flutter tests
gui-test: build-capi
    cd reader_ui && PATH="/home/alex/development/flutter/bin:$PATH" READER_CAPI_LIB="{{justfile_directory()}}/{{capi_lib}}" {{flutter_bin}} test

# Build the Flutter Linux desktop bundle
gui-build:
    cd reader_ui && PATH="/home/alex/development/flutter/bin:$PATH" {{flutter_bin}} build linux

# ==========================================
# Tests
# ==========================================

# Run Debug tests
test: build-tests
    ctest --preset tests

# Run Release tests
test-release: conan-release build-tests-release
    ctest --preset tests-release

# ==========================================
# Sanitizers
# ==========================================

# AddressSanitizer
asan:
    cmake --preset asan -Wno-dev
    cmake --build --preset asan --parallel
    ctest --preset asan

# UndefinedBehaviorSanitizer
ubsan:
    cmake --preset ubsan -Wno-dev
    cmake --build --preset ubsan --parallel
    ctest --preset ubsan

# ThreadSanitizer
tsan:
    cmake --preset tsan -Wno-dev
    cmake --build --preset tsan --parallel
    ctest --preset tsan

# MemorySanitizer
msan:
    cmake --preset msan -Wno-dev
    cmake --build --preset msan --parallel
    ctest --preset msan

# ASan + UBSan
asan-ubsan:
    cmake --preset asan-ubsan -Wno-dev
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
    cmake -DROOT="{{justfile_directory()}}" -P cmake/tools/format.cmake

# Check C++ formatting
check-format:
    cmake -DROOT="{{justfile_directory()}}" -DCHECK_FORMAT=ON -P cmake/tools/format.cmake

# ==========================================
# Static Analysis
# ==========================================

# Run cppcheck
cppcheck: configure-tests
    cppcheck --enable=warning,performance,portability --project=build/tests/compile_commands.json --file-filter="src/*" --file-filter="tests/*" --file-filter="include/*" --inline-suppr --suppress=missingIncludeSystem --suppress="preprocessorErrorDirective:external/*" --suppress=passedByValue --error-exitcode=1

# Run clang-tidy (optionally pass specific files)
lint *files: configure-tests
    cmake -DROOT="{{justfile_directory()}}" -DBUILD_DIR=build/tests -DFILES="{{files}}" -P cmake/tools/lint.cmake

# Automatically fix clang-tidy issues
fix *files: configure-tests
    cmake -DROOT="{{justfile_directory()}}" -DBUILD_DIR=build/tests -DFILES="{{files}}" -DFIX=ON -P cmake/tools/lint.cmake
    just format

# ==========================================
# Quality Checks
# ==========================================

# Tests + formatting
check: test check-format

# Formatting + static analysis
quality: check-format lint cppcheck

# All quality checks
verify: test quality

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
    cmake -E rm -rf build build-docs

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
    cmake --preset coverage -Wno-dev

# Build coverage configuration
[private]
build-coverage: configure-coverage
    cmake --build --preset coverage --parallel

# Run coverage tests
[private]
test-coverage: build-coverage
    cmake -DROOT="{{justfile_directory()}}" -P cmake/tools/clean-gcda.cmake
    ctest --preset coverage

# Capture raw coverage data
[private]
coverage-capture:
    cmake -E make_directory {{COVERAGE_DATA}}/logs
    lcov --capture \
        --directory {{COVERAGE_DIR}} \
        --output-file {{COVERAGE_DATA}}/raw.info \
        --rc branch_coverage=1

# Extract production code
[private]
coverage-filter: coverage-capture
    lcov --extract {{COVERAGE_DATA}}/raw.info \
        "{{justfile_directory()}}/src/*" \
        "{{justfile_directory()}}/include/*" \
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
    {{open_cmd}} {{COVERAGE_DATA}}/report/index.html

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

all: demo

# ==========================================
# Aliases
# ==========================================

alias g := configure
alias b := build
alias r := demo
alias run := demo
alias run-release := demo-release
alias rg := gui
alias t := test
alias f := format
alias cf := check-format
alias c := clean
alias rb := rebuild
alias cond := conan-debug
alias conr := conan-release
