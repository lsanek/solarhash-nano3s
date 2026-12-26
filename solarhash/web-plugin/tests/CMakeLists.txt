# SPDX-License-Identifier: Elastic-2.0
# SolarHash web plugin – host test with the SDK router (no hardware, no civetweb).
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Sestavení testu rozšíření webu se skutečným routerem SDK.
cmake_minimum_required(VERSION 3.16)
project(sh_web_tests C)
set(CMAKE_C_STANDARD 11)
add_compile_options(-Wall -Wextra -O2 -UNDEBUG -Wno-unused-function -Wno-unused-variable)
add_compile_definitions(TST_SKIP=77)
set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
set(WEB_DIR ${SDK}/apps/miner-web/web)
set(WTEST ${SDK}/apps/miner-web/tests)
set(CTL_DIR ${SDK}/apps/miner/miner_mgmt)
set(COMMON_DIR ${SDK}/apps/miner/common)
set(POOL_DIR ${COMMON_DIR}/pool)
find_package(OpenSSL REQUIRED)
include_directories(${SDK}/apps/miner/osif ${COMMON_DIR}/util)
add_executable(test_sh_web test_sh_web.c
    ${WEB_DIR}/router.c ${WEB_DIR}/webform.c ${WEB_DIR}/webcred.c ${WEB_DIR}/webstatus.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../sh_web.c
    ${POOL_DIR}/pool.c ${POOL_DIR}/pool_config.c
    ${CTL_DIR}/api/webauth.c ${CTL_DIR}/api/status.c
    ${COMMON_DIR}/json/jread.c ${COMMON_DIR}/json/jwrite.c ${COMMON_DIR}/ini/ini.c
    ${COMMON_DIR}/ini/ini_file.c ${COMMON_DIR}/sha/sha256.c)
target_include_directories(test_sh_web PRIVATE
    ${WTEST} ${WEB_DIR} ${CTL_DIR}/api ${POOL_DIR} ${COMMON_DIR}/json ${COMMON_DIR}/ini
    ${COMMON_DIR}/sha ${COMMON_DIR}/cfgwr ${COMMON_DIR}/proto)
target_link_libraries(test_sh_web PRIVATE pthread OpenSSL::Crypto)
# 0.7.1: the Boost table where the test can write it (the route test expects HTTP 200)
target_compile_definitions(test_sh_web PRIVATE SH_BOOST_PATH="${CMAKE_CURRENT_BINARY_DIR}/sh_boost.json"
    SH_PROFILES_PATH="${CMAKE_CURRENT_BINARY_DIR}/sh_profiles.json"
    SH_WEB_SESSIONS_PATH="${CMAKE_CURRENT_BINARY_DIR}/sh_web_sessions")
enable_testing()
add_test(NAME sh_web COMMAND test_sh_web)
