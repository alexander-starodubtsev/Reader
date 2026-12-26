add_library(reader_capi SHARED
    reader_capi.cpp
)

target_include_directories(reader_capi
    PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(reader_capi
    PUBLIC
        reader_app
    PRIVATE
        spdlog::spdlog
)

set_target_properties(reader_capi PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    POSITION_INDEPENDENT_CODE ON
)

target_compile_definitions(reader_capi PRIVATE READER_CAPI_BUILD)

if(READER_ENABLE_COVERAGE)
    target_link_libraries(reader_capi PRIVATE reader_coverage)
endif()
