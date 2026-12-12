# 把插件目录里该分发的东西拷到 exe 旁边：manifest.json、seed/，以及构建好的 web/。
# 用脚本而不用 copy_directory，是因为“只改引擎”的构建里 web/ 可能还不存在。
file(MAKE_DIRECTORY "${TARGET_DIR}")
file(COPY "${PLUGIN_DIR}/manifest.json" DESTINATION "${TARGET_DIR}")
if(EXISTS "${PLUGIN_DIR}/seed")
  file(COPY "${PLUGIN_DIR}/seed" DESTINATION "${TARGET_DIR}")
endif()
if(EXISTS "${PLUGIN_DIR}/web")
  # 先清掉旧的：构建产物的文件名带哈希，不清会越积越多。
  if(EXISTS "${TARGET_DIR}/web")
    file(REMOVE_RECURSE "${TARGET_DIR}/web")
  endif()
  file(COPY "${PLUGIN_DIR}/web" DESTINATION "${TARGET_DIR}")
endif()
