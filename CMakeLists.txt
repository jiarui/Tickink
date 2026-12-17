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

# 上面几项里静态链接进 exe 的 vcpkg 依赖，按端口名。发布包要带上它们的许可文本，见文件末尾的
# “第三方声明”。新增引擎依赖时加进来。Catch2 不在里面：它只参与测试，不随包发布。
set(TICKINK_VCPKG_DEPENDENCIES cpp-httplib md4c nlohmann-json yaml-cpp)

include(cmake/WebPlugin.cmake)

add_subdirectory(src/platform)
add_subdirectory(src/lib)
add_subdirectory(src/host)

if(TICKINK_BUILD_WEB)
  tickink_add_web_plugin(tracker)
endif()

include(CTest)
if(BUILD_TESTING)
  find_package(Catch2 3 CONFIG REQUIRED)
  add_subdirectory(tests)
endif()

# 许可证跟着发布包走：exe 和官方呈现都在这个仓库里，一份 LICENSE 管全部。它放在 plugins/ 之外，宿主不读它。
install(FILES "${CMAKE_SOURCE_DIR}/LICENSE" DESTINATION .)

# 第三方声明：随包发布的依赖都是 MIT 或 Apache-2.0，都要求随副本保留许可和版权声明。文本不手抄，取自装好的
# 依赖，写进构建目录的 licenses/，随包发布在顶层。引擎的取 vcpkg 的 share/<端口>/copyright，在这里拷；
# 前端的取 node_modules 里的许可文件，在暂存插件时拷（cmake/CopyLicenses.cmake）。每次配置先清空目录，
# 去掉的依赖不会留在包里。装的是整个目录，到打包时才看里面有什么，前端的那些那时已经拷进来了。
# 没用 vcpkg 工具链时取不到，所以只给一条警告。
if(VCPKG_INSTALLED_DIR)
  set(TICKINK_LICENSES_DIR "${CMAKE_BINARY_DIR}/licenses")
  file(REMOVE_RECURSE "${TICKINK_LICENSES_DIR}")
  file(MAKE_DIRECTORY "${TICKINK_LICENSES_DIR}")
  foreach(dependency IN LISTS TICKINK_VCPKG_DEPENDENCIES)
    set(copyright "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${dependency}/copyright")
    if(NOT EXISTS "${copyright}")
      message(FATAL_ERROR "vcpkg installed no copyright file for '${dependency}': ${copyright}")
    endif()
    file(COPY_FILE "${copyright}" "${TICKINK_LICENSES_DIR}/${dependency}.txt")
  endforeach()
  install(DIRECTORY "${TICKINK_LICENSES_DIR}/" DESTINATION licenses)
else()
  message(WARNING "Not building with the vcpkg toolchain: the package will not include the license texts of the engine's dependencies.")
endif()

# 交付物是一个压缩包：tickink.exe、LICENSE、licenses/ 加 plugins/，解压即用。构建之后在构建目录里执行
#   cpack --config CPackConfig.cmake
# zip 落在这个构建目录里，名字是 tickink-<版本>-<平台>.zip，里面带一层同名的顶层目录。Scoop 的清单
# （bucket/tickink.json）按这两样写：名字进了 url 和 extract_dir，多打进来的东西会原样装进用户的目录，
# 改名字要连清单一起改。在构建目录里执行是为了让 CPack 的临时目录 _CPack_Packages 也落在那里。
# 不用 package 预设：它要预设文件的格式版本 6，也就是 CMake 3.25 起，这里不想为一个打包命令抬高对 CMake 的要求。
set(CPACK_GENERATOR "ZIP")
set(CPACK_PACKAGE_NAME "TickInk")
string(TOLOWER "${CMAKE_SYSTEM_NAME}" TICKINK_SYSTEM_NAME)
set(CPACK_PACKAGE_FILE_NAME "tickink-${PROJECT_VERSION}-${TICKINK_SYSTEM_NAME}")
set(CPACK_OUTPUT_FILE_PREFIX "${CMAKE_BINARY_DIR}")
include(CPack)
