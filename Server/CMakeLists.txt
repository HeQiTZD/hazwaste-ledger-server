cmake_minimum_required(VERSION 3.20)
project(hazwaste_server LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

#---MySQL c API ---
set(MYSQL_ROOT "C:/MySql/mysql-8.4.8-winx64" CACHE PATH "MySQL 安装根目录")
find_path(MYSQL_INCLUDE_DIR NAMES mysql.h PATHS "${MYSQL_ROOT}/include" NO_DEFAULT_PATH)
find_library(MYSQL_LIBRARY NAMES libmysql PATHS "${MYSQL_ROOT}/lib" NO_DEFAULT_PATH)
if(NOT MYSQL_INCLUDE_DIR OR NOT MYSQL_LIBRARY)
    message(FATAL_ERROR "找不到 MySQL C API，请设置 -DMYSQL_ROOT=<路径>")
endif()

# ---- OpenSSL（MSVC 版；Bootstrap 的 PBKDF2 与 httplib HTTPS 需要）----
# 必须使用 MSVC 兼容的 OpenSSL，MSYS2 的 MinGW 库不能与 cl.exe 混用
set(OPENSSL_ROOT "C:/Program Files/OpenSSL-Win64" CACHE PATH "OpenSSL(MSVC) 根目录")
find_path(OPENSSL_INCLUDE_DIR NAMES openssl/evp.h PATHS "${OPENSSL_ROOT}/include" NO_DEFAULT_PATH)
find_library(CRYPTO_LIBRARY NAMES libcrypto PATHS "${OPENSSL_ROOT}/lib/VC/x64/MD" NO_DEFAULT_PATH)
find_library(SSL_LIBRARY NAMES libssl PATHS "${OPENSSL_ROOT}/lib/VC/x64/MD" NO_DEFAULT_PATH)
if(NOT OPENSSL_INCLUDE_DIR OR NOT CRYPTO_LIBRARY OR NOT SSL_LIBRARY)
    message(FATAL_ERROR "找不到 MSVC 版 OpenSSL，请设置 -DOPENSSL_ROOT=<路径>")
endif()

# OpenSSL 运行期 DLL（按安装版本查找，兼容 3.x/4.x 命名）
find_file(OPENSSL_SSL_DLL NAMES libssl-4-x64.dll libssl-3-x64.dll
          PATHS "${OPENSSL_ROOT}/bin" NO_DEFAULT_PATH)
find_file(OPENSSL_CRYPTO_DLL NAMES libcrypto-4-x64.dll libcrypto-3-x64.dll
          PATHS "${OPENSSL_ROOT}/bin" NO_DEFAULT_PATH)
if(NOT OPENSSL_SSL_DLL OR NOT OPENSSL_CRYPTO_DLL)
    message(FATAL_ERROR "找不到 OpenSSL 运行期 DLL，请检查 -DOPENSSL_ROOT=<路径>")
endif()

add_executable(hazwaste_server
    src/main.cpp
    src/HaConfig.cpp
    src/HaDatabase.cpp
    src/HaLogger.cpp
    src/HaBootstrap.cpp
)

target_include_directories(hazwaste_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
    ${MYSQL_INCLUDE_DIR}
    ${OPENSSL_INCLUDE_DIR}
)

target_compile_definitions(hazwaste_server PRIVATE
    CPPHTTPLIB_OPENSSL_SUPPORT
)

if(MSVC)
    target_compile_options(hazwaste_server PRIVATE /utf-8)
    target_compile_definitions(hazwaste_server PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

target_link_libraries(hazwaste_server PRIVATE
    ${MYSQL_LIBRARY}
    ${SSL_LIBRARY}
    ${CRYPTO_LIBRARY}
)

if(WIN32)
    target_link_libraries(hazwaste_server PRIVATE ws2_32 crypt32)
endif()

# 构建后拷贝运行期依赖与配置
add_custom_command(TARGET hazwaste_server POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${MYSQL_ROOT}/lib/libmysql.dll"
          "$<TARGET_FILE_DIR:hazwaste_server>"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${OPENSSL_SSL_DLL}"
          "$<TARGET_FILE_DIR:hazwaste_server>"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${OPENSSL_CRYPTO_DLL}"
          "$<TARGET_FILE_DIR:hazwaste_server>"
)

# 运行时显式指定配置路径，不随二进制文件分发凭据。
option(HA_BUILD_CHECKS "Build local database checks" OFF)
if(HA_BUILD_CHECKS)
    add_executable(db_check tests/db_check.cpp src/HaConfig.cpp src/HaDatabase.cpp)
    target_include_directories(db_check PRIVATE src "${MYSQL_INCLUDE_DIR}")
    target_compile_options(db_check PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_link_libraries(db_check PRIVATE "${MYSQL_LIBRARY}" ws2_32)
    add_dependencies(db_check hazwaste_server)
endif()
