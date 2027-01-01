add_library(tickink_platform STATIC
  src/file.cpp
  src/path.cpp
)
add_library(tickink::platform ALIAS tickink_platform)

target_include_directories(tickink_platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

if(WIN32)
  target_sources(tickink_platform PRIVATE
    src/instance_file_win.cpp
    src/network_win.cpp
    src/process_win.cpp
    src/system_win.cpp
  )
  target_link_libraries(tickink_platform PUBLIC shell32 ole32 ws2_32)
else()
  target_sources(tickink_platform PRIVATE
    src/instance_file_posix.cpp
    src/network_posix.cpp
    src/process_posix.cpp
    src/system_posix.cpp
  )
endif()
