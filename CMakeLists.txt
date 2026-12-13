cmake_minimum_required(VERSION 3.24)

project(TickInk VERSION 0.1.0 LANGUAGES CXX)

# 库和 CRT 都静态链接，得到不依赖 VC 运行库的单个 exe。依赖用的是 x64-windows-static 三元组，
# 它们也是 /MT，这里必须和它们一致。要在定义任何目标之前设。
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 呈现的前端随插件（plugins/<name>/web）一起分发。只改引擎时可以关掉：
# 关掉之后 web/ 不构建，宿主启动时跳过这个呈现并给一条警告。
option(TICKINK_BUILD_WEB "Build the presentation front-ends with npm" ON)

# 警告等级最高且视为错误。第三方头文件按 <> 引入，不参与告警；自己的头文件一律用 "" 引入。
if(MSVC)
  add_compile_options(/W4 /WX /EHsc /permissive- /utf-8 /external:anglebrackets /external:W0)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
  add_compile_definitions(_WIN32_WINNT=0x0A00)
  # vcpkg 装的头文件有些内部用 "" 引入自己人，按目录一并算作第三方。
  if(VCPKG_INSTALLED_DIR)
    add_compile_options("/external:I${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/include")
  endif()
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()

find_package(Threads REQUIRED)
find_package(httplib CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(md4c CONFIG REQUIRED)
find_package(yaml-cpp CONFIG REQUIRED)

include(cmake/WebPlugin.cmake)

add_subdirectory(src/platform)
add_subdirectory(src/lib)
add_subdirectory(src/host)

if(TICKINK_BUILD_WEB)
  tickink_add_web_plugin(tasks)
endif()

include(CTest)
if(BUILD_TESTING)
  find_package(Catch2 3 CONFIG REQUIRED)
  add_subdirectory(tests)
endif()

# 许可证跟着发布包走：exe 和官方呈现都在这个仓库里，一份 LICENSE 管全部。它放在 plugins/ 之外，宿主不读它。
install(FILES "${CMAKE_SOURCE_DIR}/LICENSE" DESTINATION .)

# 交付物是一个压缩包：tickink.exe、LICENSE 加 plugins/，解压即用（设计文档 14.3）。构建之后在构建目录里执行
#   cpack --config CPackConfig.cmake
# zip 落在这个构建目录里，名字是 tickink-<版本>-<平台>.zip。在构建目录里执行是为了让 CPack 的临时目录
# _CPack_Packages 也落在那里。不用 package 预设：它要预设文件的格式版本 6，也就是 CMake 3.25 起，
# 这里不想为一个打包命令抬高对 CMake 的要求。
set(CPACK_GENERATOR "ZIP")
set(CPACK_PACKAGE_NAME "TickInk")
string(TOLOWER "${CMAKE_SYSTEM_NAME}" TICKINK_SYSTEM_NAME)
set(CPACK_PACKAGE_FILE_NAME "tickink-${PROJECT_VERSION}-${TICKINK_SYSTEM_NAME}")
set(CPACK_OUTPUT_FILE_PREFIX "${CMAKE_BINARY_DIR}")
include(CPack)
