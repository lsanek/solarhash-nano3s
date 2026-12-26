# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware plugin for miner_web (Canaan SDK WEB_PLUGIN).
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Přidá naše rozšíření webu do miner_web při sestavení.
#
# Included by apps/miner-web/CMakeLists.txt when -DWEB_PLUGIN=ON
# -DWEB_PLUGIN_DIR=<this directory>; replaces web/web_plugin_stub.c.
target_sources(miner_web PRIVATE ${CMAKE_CURRENT_LIST_DIR}/sh_web.c)
