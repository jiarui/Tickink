add_executable(tickink_tests
  support/temp_dir.cpp
  test_frontmatter.cpp
  test_host.cpp
  test_library.cpp
  test_query.cpp
  test_render.cpp
  test_rewrite.cpp
  test_types.cpp
  test_write.cpp
)

target_link_libraries(tickink_tests PRIVATE tickink::host Catch2::Catch2WithMain)
target_include_directories(tickink_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

include(Catch)
catch_discover_tests(tickink_tests)
