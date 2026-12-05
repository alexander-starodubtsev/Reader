find_package(GTest REQUIRED)
include(GoogleTest)

# ----- Общие фикстуры -----
add_library(reader_test_fixtures STATIC
    audio/AudioFixtures.cpp
)
target_include_directories(reader_test_fixtures PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(reader_test_fixtures PUBLIC reader_audio)
target_compile_features(reader_test_fixtures PUBLIC cxx_std_20)

# ----- Хелпер для настройки тестовых таргетов -----
function(reader_add_test name)
    add_executable(${name} audio/${name}.cpp)
    target_link_libraries(${name} PRIVATE
        reader_test_fixtures
        GTest::gtest
        GTest::gtest_main
    )
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4)
    else()
        target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    gtest_discover_tests(${name} PROPERTIES TIMEOUT 180)
endfunction()

reader_add_test(test_audio_decoder)
reader_add_test(test_audio_library_database)
reader_add_test(test_audio_segment_transcriber)
reader_add_test(test_audio_transcriber)
