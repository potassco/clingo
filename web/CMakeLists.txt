# [[[source: .
set(ide_source_group "Source Files")
set(source-group
    "main.cc")
source_group("${ide_source_group}" FILES ${source-group})
set(source
    ${source-group})
# ]]]

add_executable(clingo-web)
target_sources(clingo-web PRIVATE ${source})
potassco_target_properties(TARGETS clingo-web FOLDER exe SUBDIR web)
set_target_properties(clingo-web PROPERTIES
    OUTPUT_NAME clingo
)
target_compile_definitions(clingo-web PRIVATE CLINGO_BUILD_WEB)
target_link_libraries(clingo-web PRIVATE clingo embind)
target_link_options(clingo-web PRIVATE
    -sENVIRONMENT=worker
    -sMODULARIZE=1
    -sFORCE_FILESYSTEM=1
    -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,FS)
target_include_directories(clingo-web PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
