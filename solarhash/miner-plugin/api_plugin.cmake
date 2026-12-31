# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Seznam našich zdrojáků, které se přidají do core_miner a mm_miner při sestavení.
#
# Included by apps/miner/CMakeLists.txt when -DAPI_PLUGIN=ON
# -DAPI_PLUGIN_DIR=<this directory>.
target_include_directories(core_miner PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_sources(core_miner PRIVATE ${CMAKE_CURRENT_LIST_DIR}/sh_power.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_ct_none.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_fan_core.c ${CMAKE_CURRENT_LIST_DIR}/sh_net.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_tune_core.c ${CMAKE_CURRENT_LIST_DIR}/sh_wifi_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_auto.c ${CMAKE_CURRENT_LIST_DIR}/sh_auto_run.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_auto_core.c
 ${CMAKE_CURRENT_LIST_DIR}/sh_learn.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_learn_core.c ${CMAKE_CURRENT_LIST_DIR}/sh_chip.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_chip_core.c ${CMAKE_CURRENT_LIST_DIR}/sh_health_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_stat.c ${CMAKE_CURRENT_LIST_DIR}/sh_stat_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_tls.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_lic.c ${CMAKE_CURRENT_LIST_DIR}/sh_lic_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_pools.c ${CMAKE_CURRENT_LIST_DIR}/sh_pools_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_light_core.c ${CMAKE_CURRENT_LIST_DIR}/sh_pname.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_pname_core.c ${CMAKE_CURRENT_LIST_DIR}/sh_bbox_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_wnet.c ${CMAKE_CURRENT_LIST_DIR}/sh_wnet_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_app.c ${CMAKE_CURRENT_LIST_DIR}/sh_flash.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_signal.c ${CMAKE_CURRENT_LIST_DIR}/sh_signal_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_split.c ${CMAKE_CURRENT_LIST_DIR}/sh_split_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_pstat.c ${CMAKE_CURRENT_LIST_DIR}/sh_pstat_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_sv2.c ${CMAKE_CURRENT_LIST_DIR}/sh_sv2_core.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_diary_core.c)
# Změna B (sh-fan): the pure logic and the op parser go to mc_ctrl_args, which
# core_miner and mm_miner both link; sh_fan_mm.c is only pulled in by mm_miner
# (its route table and V/F tick name the symbols), so core_miner stays without
# the mm_* references.
# 0.8.10: sh_tls.c loads libssl with dlopen (glibc older than 2.34 keeps it in libdl)
target_link_libraries(core_miner PRIVATE ${CMAKE_DL_LIBS})
target_sources(mc_ctrl_args PRIVATE ${CMAKE_CURRENT_LIST_DIR}/sh_fan.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_fan_args.c ${CMAKE_CURRENT_LIST_DIR}/sh_fan_mm.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_tune.c ${CMAKE_CURRENT_LIST_DIR}/sh_tune_args.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_tune_mm.c ${CMAKE_CURRENT_LIST_DIR}/sh_plugin_mm.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_pover_mm.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_wifi.c ${CMAKE_CURRENT_LIST_DIR}/sh_wifi_mm.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_health.c ${CMAKE_CURRENT_LIST_DIR}/sh_light.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_light_mm.c ${CMAKE_CURRENT_LIST_DIR}/sh_bbox.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_bbox_mm.c ${CMAKE_CURRENT_LIST_DIR}/sh_sound_mm.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_sound.c ${CMAKE_CURRENT_LIST_DIR}/sh_src.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_src_mm.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_trace.c ${CMAKE_CURRENT_LIST_DIR}/sh_trace_mm.c
    ${CMAKE_CURRENT_LIST_DIR}/sh_diary.c)
target_include_directories(mc_ctrl_args PRIVATE ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/app ${CMAKE_CURRENT_SOURCE_DIR}/miner_mgmt/cali
    ${CMAKE_CURRENT_SOURCE_DIR}/miner_mgmt/ctrl ${CMAKE_CURRENT_SOURCE_DIR}/hal/board
    ${CMAKE_CURRENT_SOURCE_DIR}/hal/platform/linux ${CMAKE_CURRENT_SOURCE_DIR}/miner_core/api
    ${CMAKE_CURRENT_SOURCE_DIR}/miner_mgmt/net)
