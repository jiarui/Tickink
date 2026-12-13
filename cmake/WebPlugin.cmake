# 构建一个呈现插件的前端，并把该分发的文件放到 exe 旁边。
# 源码在 plugins/<name>/frontend，产物写进 plugins/<name>/web（宿主把整个 web/ 挂在插件前缀下）。
#
# 两个函数分开，是因为 add_custom_command(TARGET ...) 只能在创建 tickink 的目录里调用：
# 根目录负责前端构建，src/host 负责在链接之后把文件拷到 exe 旁边。

function(tickink_add_web_plugin name)
  set(plugin_dir "${CMAKE_SOURCE_DIR}/plugins/${name}")
  set(frontend_dir "${plugin_dir}/frontend")

  find_program(NPM_EXECUTABLE NAMES npm npm.cmd)
  if(NOT NPM_EXECUTABLE)
    message(FATAL_ERROR
      "npm is needed to build the '${name}' front-end. Install Node, or configure with -DTICKINK_BUILD_WEB=OFF "
      "to build only the engine (the presentation will be skipped at runtime).")
  endif()

  set(stamp "${CMAKE_CURRENT_BINARY_DIR}/plugins/${name}/npm.stamp")
  add_custom_command(
    OUTPUT "${stamp}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/plugins/${name}"
    COMMAND "${NPM_EXECUTABLE}" ci --no-audit --no-fund
    COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
    WORKING_DIRECTORY "${frontend_dir}"
    DEPENDS "${frontend_dir}/package.json" "${frontend_dir}/package-lock.json"
    COMMENT "Installing the ${name} front-end dependencies"
    VERBATIM)

  # 构建配置和 public/ 里的静态文件也算源码：改了它们要重新构建。
  file(GLOB_RECURSE web_sources CONFIGURE_DEPENDS
    "${frontend_dir}/src/*" "${frontend_dir}/public/*" "${frontend_dir}/index.html" "${frontend_dir}/vite.config.ts"
    "${frontend_dir}/tsconfig.json" "${frontend_dir}/svelte.config.js")
  add_custom_command(
    OUTPUT "${plugin_dir}/web/index.html"
    COMMAND "${NPM_EXECUTABLE}" run build
    DEPENDS "${stamp}" ${web_sources}
    WORKING_DIRECTORY "${frontend_dir}"
    COMMENT "Building the ${name} front-end"
    VERBATIM)

  add_custom_target(${name}_web ALL DEPENDS "${plugin_dir}/web/index.html")
  add_dependencies(tickink ${name}_web)
endfunction()

# BUNDLED 列的是前端里会打进 web/ 的第三方包，按包名，它们的许可文本要随发布包分发。
# 不从 package.json 推：编进产物的是哪些包只有构建知道，比如 clsx 是 Svelte 的运行时带进来的。
function(tickink_stage_plugin name)
  cmake_parse_arguments(STAGE "" "" "BUNDLED" ${ARGN})

  # 做成一个总是运行的目标：只改前端时 exe 不会重新链接，挂在 POST_BUILD 上就拷不到新资源。
  # 清单里的 @TICKINK_VERSION@ 也在这时换成 project() 的版本。
  # 许可文件在 npm ci 之后才有，所以收集许可文本排在暂存插件之后，放在同一个目标里。
  add_custom_target(${name}_stage ALL
    COMMAND "${CMAKE_COMMAND}"
      "-DPLUGIN_DIR=${CMAKE_SOURCE_DIR}/plugins/${name}"
      "-DTICKINK_VERSION=${PROJECT_VERSION}"
      "-DTARGET_DIR=$<TARGET_FILE_DIR:tickink>/plugins/${name}"
      -P "${CMAKE_SOURCE_DIR}/cmake/CopyPlugin.cmake"
    COMMAND "${CMAKE_COMMAND}"
      "-DFRONTEND_DIR=${CMAKE_SOURCE_DIR}/plugins/${name}/frontend"
      "-DPACKAGES=${STAGE_BUNDLED}"
      "-DOUTPUT_DIR=${CMAKE_BINARY_DIR}/licenses"
      -P "${CMAKE_SOURCE_DIR}/cmake/CopyLicenses.cmake"
    DEPENDS tickink ${name}_web
    COMMENT "Staging the ${name} presentation next to the executable"
    VERBATIM)
endfunction()
