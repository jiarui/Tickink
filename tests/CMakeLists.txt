add_executable(tickink_tests
  support/temp_dir.cpp
  test_bench.cpp
  test_cli.cpp
  test_frontmatter.cpp
  test_host.cpp
  test_host_query.cpp
  test_identity.cpp
  test_library.cpp
  test_plugin.cpp
  test_query.cpp
  test_query_model.cpp
  test_render.cpp
  test_rewrite.cpp
  test_trace.cpp
  test_types.cpp
  test_write.cpp
)

target_link_libraries(tickink_tests PRIVATE tickink::host Catch2::Catch2WithMain)
target_include_directories(tickink_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# 种子回归测试直接读源码里的插件目录，保证 manifest 和 seed 不漂。
target_compile_definitions(tickink_tests PRIVATE TICKINK_SOURCE_PLUGINS_DIR="${CMAKE_SOURCE_DIR}/plugins/tracker")

include(Catch)
catch_discover_tests(tickink_tests)
