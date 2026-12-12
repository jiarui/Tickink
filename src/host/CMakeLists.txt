# 宿主：命令行、HTTP 服务、插件加载。做成库是为了测试能链进来；exe 只有一个 main。
add_library(tickink_host STATIC
  src/api.cpp
  src/cli.cpp
  src/instance.cpp
  src/plugin.cpp
  src/serialize.cpp
  src/server.cpp
)
add_library(tickink::host ALIAS tickink_host)

target_include_directories(tickink_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(tickink_host PUBLIC TICKINK_VERSION="${PROJECT_VERSION}")
target_link_libraries(tickink_host
  PUBLIC tickink::lib httplib::httplib nlohmann_json::nlohmann_json
)

add_executable(tickink src/main.cpp)
target_link_libraries(tickink PRIVATE tickink::host)

if(TICKINK_BUILD_WEB)
  tickink_stage_plugin(tasks)
endif()
