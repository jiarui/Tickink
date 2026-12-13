# 把插件目录里该分发的东西拷到 exe 旁边：manifest.json、seed/，以及构建好的 web/。
# 用脚本而不用 copy_directory，是因为“只改引擎”的构建里 web/ 可能还不存在。
file(MAKE_DIRECTORY "${TARGET_DIR}")
# 清单里的 @TICKINK_VERSION@ 换成 project() 的版本：版本只在 CMakeLists.txt 里改，不手写进清单。
# 换行固定成 LF：configure_file 默认按平台换行，Windows 上会把暂存的清单写成 CRLF。
configure_file("${PLUGIN_DIR}/manifest.json" "${TARGET_DIR}/manifest.json" @ONLY NEWLINE_STYLE LF)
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
