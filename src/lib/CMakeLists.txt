add_library(tickink_lib STATIC
  src/frontmatter/parse.cpp
  src/frontmatter/rewrite.cpp
  src/frontmatter/value.cpp
  src/frontmatter/yaml.cpp
  src/library/attachments.cpp
  src/library/collection.cpp
  src/library/convert.cpp
  src/library/document.cpp
  src/library/library.cpp
  src/library/links.cpp
  src/library/paths.cpp
  src/library/query/catalog.cpp
  src/library/query/evaluate.cpp
  src/library/query/expand.cpp
  src/library/query/facets.cpp
  src/library/query/filter.cpp
  src/library/query/projection.cpp
  src/library/query/rows.cpp
  src/library/query/scope.cpp
  src/library/query/sync.cpp
  src/library/query/trace.cpp
  src/library/scan.cpp
  src/library/tombstone.cpp
  src/library/type_loader.cpp
  src/library/upload.cpp
  src/library/validate.cpp
  src/library/write.cpp
  src/model/document.cpp
  src/model/error.cpp
  src/model/field_value.cpp
  src/model/lang.cpp
  src/model/scalar.cpp
  src/model/types.cpp
  src/model/utf8.cpp
  src/render/render.cpp
)
add_library(tickink::lib ALIAS tickink_lib)

target_include_directories(tickink_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# 库不含 HTTP：yaml-cpp 和 md4c 只在库内部用，不出现在公开头文件里。
target_link_libraries(tickink_lib
  PUBLIC tickink::platform
  PRIVATE md4c::md4c yaml-cpp::yaml-cpp
)
