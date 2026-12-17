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
  # BUNDLED 列的是编进 web/ 的第三方包，它们的许可文本随发布包分发：Svelte 的运行时和它带进来的 clsx，
  # 还有 DOMPurify。前端换了依赖之后要核对这份名单：临时开着 sourcemap 构建到别处，看 .map 的 sources 里
  # 有 node_modules/ 下的哪些包，比如 npx vite build --outDir <临时目录> --sourcemap。
  tickink_stage_plugin(tracker BUNDLED svelte clsx dompurify)
endif()

# 交付物是解压即用的目录：exe 加上它旁边的 plugins/。插件文件由 tickink_stage_plugin 在构建时放好，
# 所以装的是构建目录里实际存在的那一份（规则到 install 时才求值）。打包见根目录的 CPack 设置。
install(TARGETS tickink RUNTIME DESTINATION .)
if(TICKINK_BUILD_WEB)
  install(DIRECTORY "$<TARGET_FILE_DIR:tickink>/plugins/" DESTINATION plugins)
endif()
