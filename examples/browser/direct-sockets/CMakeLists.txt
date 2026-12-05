cmake_minimum_required(VERSION 3.16)
project(libzt_browser_direct_sockets LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    message(FATAL_ERROR "Build this example with emcmake and the Emscripten toolchain")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)

get_filename_component(LIBZT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." REALPATH)
set(ZT_ROOT "${LIBZT_ROOT}/ext/ZeroTierOne")
file(GLOB ZT_CORE_SOURCES CONFIGURE_DEPENDS "${ZT_ROOT}/node/*.cpp")

add_executable(zt-browser-node
    node.cpp
    ${ZT_CORE_SOURCES}
    "${ZT_ROOT}/osdep/OSUtils.cpp")

target_include_directories(zt-browser-node PRIVATE
    "${ZT_ROOT}/include"
    "${ZT_ROOT}/node"
    "${ZT_ROOT}/osdep"
    "${ZT_ROOT}/ext"
    "${ZT_ROOT}/ext/prometheus-cpp-lite-1.0/core/include"
    "${ZT_ROOT}/ext/prometheus-cpp-lite-1.0/simpleapi/include"
    "${LIBZT_ROOT}/ext/libnatpmp")

# The ZeroTier core uses pthread mutexes, even though this browser adapter
# drives the node serially from the browser event loop.
target_compile_definitions(zt-browser-node PRIVATE __UNIX_LIKE__)
target_compile_options(zt-browser-node PRIVATE -pthread)
target_link_options(zt-browser-node PRIVATE
    -pthread
    "-sPTHREAD_POOL_SIZE=1"
    "-sALLOW_MEMORY_GROWTH=1"
    "-sMODULARIZE=1"
    "-sEXPORT_ES6=1"
    "-sENVIRONMENT=web"
    "-sEXPORTED_FUNCTIONS=['_zt_start','_zt_join','_zt_receive','_zt_tick','_zt_status_json','_zt_send_probe','_zt_set_local_port','_zt_stop','_malloc','_free']"
    "-sEXPORTED_RUNTIME_METHODS=['UTF8ToString','allocateUTF8']")

set_target_properties(zt-browser-node PROPERTIES SUFFIX ".mjs")
