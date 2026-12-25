# 把插件目录里该分发的东西拷到 exe 旁边：manifest.json、种子，以及构建好的 web/。
# 用脚本而不用 copy_directory，是因为“只改引擎”的构建里 web/ 可能还不存在。
file(MAKE_DIRECTORY "${TARGET_DIR}")
# 清单里的 @TICKINK_VERSION@ 换成 project() 的版本：版本只在 CMakeLists.txt 里改，不手写进清单。
# 换行固定成 LF：configure_file 默认按平台换行，Windows 上会把暂存的清单写成 CRLF。
configure_file("${PLUGIN_DIR}/manifest.json" "${TARGET_DIR}/manifest.json" @ONLY NEWLINE_STYLE LF)
# 种子按清单拷，清单是唯一的出处：写一个目录名是默认的那一套；写成“名字: 目录”是好几套，每一套都拷。
# 不按目录名猜（比如把 seed-* 都拷过去），那样清单和暂存脚本各有一份规则，迟早对不上。
# 先清后拷：file(COPY) 只往里加，种子里删掉的文件会留在暂存目录里，tickink init 再把它拷进新库。
function(stage_seed seed_dir)
  if(EXISTS "${TARGET_DIR}/${seed_dir}")
    file(REMOVE_RECURSE "${TARGET_DIR}/${seed_dir}")
  endif()
  file(COPY "${PLUGIN_DIR}/${seed_dir}" DESTINATION "${TARGET_DIR}")
endfunction()
file(READ "${PLUGIN_DIR}/manifest.json" manifest)
string(JSON seed_kind ERROR_VARIABLE seed_error TYPE "${manifest}" seed)
if(NOT seed_error)
  if(seed_kind STREQUAL "STRING")
    string(JSON seed_dir GET "${manifest}" seed)
    if(EXISTS "${PLUGIN_DIR}/${seed_dir}")
      stage_seed("${seed_dir}")
    endif()
  elseif(seed_kind STREQUAL "OBJECT")
    # string(JSON) 列不出一个对象的键，只能把这段对象当成文本认一遍。名字是小写标识符，目录是不带引号和
    # 反斜杠的相对路径：宿主加载时也只认这两种写法，别的写法整个插件都会被跳过。
    # 认出来的套数要和 LENGTH 对得上，对不上就让构建失败：悄悄漏掉一套，到 init 时才发现。
    string(JSON seed_text GET "${manifest}" seed)
    string(JSON seed_count LENGTH "${manifest}" seed)
    string(REGEX MATCHALL "\"[a-z0-9-]+\"[ \t\r\n]*:[ \t\r\n]*\"[^\"]*\"" pairs "${seed_text}")
    list(LENGTH pairs pair_count)
    if(NOT pair_count EQUAL seed_count)
      message(FATAL_ERROR "cannot read the seed sets of ${PLUGIN_DIR}/manifest.json: "
                          "write each as \"name\": \"directory\"")
    endif()
    foreach(pair IN LISTS pairs)
      string(REGEX MATCH "^\"([a-z0-9-]+)\"[ \t\r\n]*:[ \t\r\n]*\"([^\"]*)\"$" whole "${pair}")
      set(seed_dir "${CMAKE_MATCH_2}")
      if(EXISTS "${PLUGIN_DIR}/${seed_dir}")
        stage_seed("${seed_dir}")
      endif()
    endforeach()
  endif()
endif()
if(EXISTS "${PLUGIN_DIR}/web")
  # 先清掉旧的：构建产物的文件名带哈希，不清会越积越多。
  if(EXISTS "${TARGET_DIR}/web")
    file(REMOVE_RECURSE "${TARGET_DIR}/web")
  endif()
  file(COPY "${PLUGIN_DIR}/web" DESTINATION "${TARGET_DIR}")
endif()
