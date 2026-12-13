# 把前端里会打进 web/ 的第三方包的许可文本拷进发布包的 licenses/ 目录。
#   cmake -DFRONTEND_DIR=<frontend 目录> "-DPACKAGES=<包名;包名>" -DOUTPUT_DIR=<licenses 目录> -P CopyLicenses.cmake
#
# 许可文件在 npm ci 之后才有，所以挂在暂存插件的目标上、排在它后面。名字是 <包>.txt；一个包带几份的
# （双许可的 DOMPurify）每份一个文件，叫 <包>-<原文件名>，都是原样拷贝。
# 一份都找不到就报错：悄悄漏掉一个，发布包就不满足那个包的许可。
#
# PACKAGES 是明确的名单，不从 package.json 推：编进产物的是哪些包只有构建知道，clsx 就是 Svelte 的
# 运行时带进来的。名单在 src/host/CMakeLists.txt 的 BUNDLED 里，核对的办法见 plugins/tasks/README.md。
file(MAKE_DIRECTORY "${OUTPUT_DIR}")
foreach(package IN LISTS PACKAGES)
  # 匹配区分大小写，而文件名的大小写各包不一样：clsx 是小写的 license，其余多半是大写的 LICENSE。
  file(GLOB texts LIST_DIRECTORIES false
    "${FRONTEND_DIR}/node_modules/${package}/LICENSE*"
    "${FRONTEND_DIR}/node_modules/${package}/LICENCE*"
    "${FRONTEND_DIR}/node_modules/${package}/license*"
    "${FRONTEND_DIR}/node_modules/${package}/licence*")
  list(SORT texts)
  if(NOT texts)
    message(FATAL_ERROR "no license file under node_modules/${package}. Its text has to ship in the package: "
      "add the file name to the patterns in cmake/CopyLicenses.cmake.")
  endif()
  list(LENGTH texts count)
  if(count EQUAL 1)
    file(COPY_FILE "${texts}" "${OUTPUT_DIR}/${package}.txt")
  else()
    foreach(text IN LISTS texts)
      cmake_path(GET text FILENAME name)
      file(COPY_FILE "${text}" "${OUTPUT_DIR}/${package}-${name}")
    endforeach()
  endif()
endforeach()
