cmake_minimum_required(VERSION 3.24)
project(altera LANGUAGES CXX)

# LR_SIM_ONLY - configure only the headless life-sim: lr_sim,
# lr_combat, lr_sim_runner, lr_combat_tables and their tests. No
# fetches, no engine, no SDL/D3D12, no shaders or assets, so a configure takes
# seconds and a build needs nothing but a C++20 compiler (Linux included).
# Used by the "sim" presets (CMakePresets.json, build dir cmake-build-sim) and
# tools/check_fast.bat. The shared cmake-build-windows stays the full build.
option(LR_SIM_ONLY "Configure only the headless life-sim and its tests" OFF)

if(NOT LR_SIM_ONLY)
include(FetchContent)

# EnTT is header-only. Keep it as a fetched, pinned dependency so the
# simulation can use an ECS without coupling itself to SDL or the renderer.
FetchContent_Declare(EnTT
        GIT_REPOSITORY https://github.com/skypjack/entt.git
        GIT_TAG v3.15.0
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(EnTT)

# zstd compresses the world's chunk files (engine/world_store). A pinned fetch
# like EnTT and SDL, built static and without its command-line programs: the
# engine needs the library, not a second copy of the zstd tool.
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "" FORCE)
set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zstd
        GIT_REPOSITORY https://github.com/facebook/zstd.git
        GIT_TAG v1.5.7
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR build/cmake
        EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(zstd)

# zlib is used by engine/world_source/png_io for PNG inflate/deflate. Fetch a
# pinned static copy so Windows builds do not depend on a separately installed
# SDK package being present for FindZLIB.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zlib
        GIT_REPOSITORY https://github.com/madler/zlib.git
        GIT_TAG v1.3.1
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(zlib)
if(TARGET zlibstatic AND NOT TARGET ZLIB::ZLIB)
    add_library(ZLIB::ZLIB ALIAS zlibstatic)
elseif(TARGET zlib AND NOT TARGET ZLIB::ZLIB)
    add_library(ZLIB::ZLIB ALIAS zlib)
endif()

# meshoptimizer - offline only: tools/model_simplify reduces the multi-million
# triangle source plants and rocks (assets/models/polyhaven) to import budgets.
# Nothing in the engine links it.
FetchContent_Declare(meshoptimizer
        GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
        GIT_TAG v1.1
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(meshoptimizer)
endif() # NOT LR_SIM_ONLY

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ASR_BUILD_CLIENT "Build the SDL3 graphical client" ON)
option(ASR_BUILD_ENGINE_EDITOR "Build the standalone engine module editor" ${ASR_BUILD_CLIENT})
option(ASR_ENGINE_EDITOR_GPU "Use the engine GPU viewport (OFF keeps a DXC-free CPU editor)" ON)
option(ASR_BUILD_TESTS "Build the test suite" ON)
option(ASR_TEST_GPU "Register tests requiring a window system and GPU with CTest" OFF)
option(ASR_ENABLE_PROFILING "Legacy default for ASR_ENABLE_DIAGNOSTICS" OFF)
option(ASR_ENABLE_DIAGNOSTICS "Compile metrics, profiling UI, traces and diagnostic readbacks" ${ASR_ENABLE_PROFILING})
# Retain old source guards/tool configurations; the new master switch wins.
set(ASR_ENABLE_PROFILING ${ASR_ENABLE_DIAGNOSTICS})
option(ASR_ENABLE_FPS "Compile the lightweight wall-clock FPS display" ON)
# The frame counter stands on its own, and used to not: it was ANDed with the
# diagnostics switch, so with diagnostics off - which is how this is normally
# built - the one number anybody actually wants while flying around was compiled
# out along with the profiler. It is two doubles and a counter; it does not need
# the machinery it was chained to.
add_compile_definitions(ASR_ENABLE_PROFILING=$<BOOL:${ASR_ENABLE_PROFILING}>
        ASR_ENABLE_DIAGNOSTICS=$<BOOL:${ASR_ENABLE_DIAGNOSTICS}>
        ASR_ENABLE_FPS=$<BOOL:${ASR_ENABLE_FPS}>)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

# Debug builds this engine at -Og, not -O0, and the reason is that -O0 does not
# produce a program anybody can look at.
#
# Nearly everything here is written to be free after inlining: every arithmetic
# operator on core::Fixed is a function, the surface a mesh is built from
# arrives as a std::function called millions of times a page, and the geometry
# is templates throughout. At -O0 none of that is folded, so the same frame
# costs several times what it costs when built to run - and the frame rate,
# which is the thing most often being judged, becomes a number about the
# compiler rather than about the game. A day went into "why is this thirty
# frames a second" that was only ever the profile.
#
# -Og keeps the debugger honest: it is the optimisation level clang documents
# for debugging, line tables stay usable and variables mostly survive. Asserts
# stay on, because NDEBUG is what a debug build is FOR - the slowness never was.
#
# Written only when it is still CMake's own default. Forcing it on every
# configure rewrites the cache every time, and a rewritten cache is a reason to
# reconfigure - which on this project means rebuilding the vendored shader
# compiler, half an hour of it, for a flag nobody changed.
if(CMAKE_CXX_FLAGS_DEBUG STREQUAL "-g")
    set(CMAKE_C_FLAGS_DEBUG "-Og -g" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_DEBUG "-Og -g" CACHE STRING "" FORCE)
endif()

add_library(asr_warnings INTERFACE)
target_compile_options(asr_warnings INTERFACE
        $<$<AND:$<CXX_COMPILER_ID:AppleClang,Clang,GNU>,$<CXX_COMPILER_FRONTEND_VARIANT:GNU>>:-Wall -Wextra -Wpedantic -Wno-unused-parameter>
        # clang-cl reads -Wall as -Weverything: a gigabyte of C++98-compat noise per build.
        $<$<AND:$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_FRONTEND_VARIANT:MSVC>>:/W3 -Wno-unused-parameter>
        # MSVC: Allow multiple processes to write to the same .PDB file during parallel compilation
        $<$<CXX_COMPILER_ID:MSVC>:/FS>
        # CMake's MSVC-style RelWithDebInfo is /O2 /Ob1: only functions marked inline
        # get inlined. clang/gcc RelWithDebInfo (-O2 -g) inline freely; match that.
        $<$<AND:$<CONFIG:RelWithDebInfo>,$<CXX_COMPILER_FRONTEND_VARIANT:MSVC>>:/Ob2>)

# Vendored single-header JSON (content is declarative text data, GDD 11).
add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json INTERFACE ${CMAKE_SOURCE_DIR}/third_party)

if(NOT LR_SIM_ONLY)
# ---------------------------------------------------------------------------
# engine/core - fixed point, deterministic RNG, ids, calendar. No game concepts.
# ---------------------------------------------------------------------------
add_library(asr_core STATIC
        src/engine/core/fixed.cpp
        src/engine/core/geometry.cpp
        src/engine/core/time.cpp
        src/engine/core/profiler.cpp)
target_include_directories(asr_core PUBLIC src)
target_link_libraries(asr_core PRIVATE asr_warnings)
# Fixed divides __int128. clang-cl lowers that to __divti3, which the MSVC
# runtime does not have; it lives in clang's own builtins library.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    get_filename_component(ASR_CLANG_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
    file(GLOB ASR_CLANG_BUILTINS "${ASR_CLANG_BIN}/../lib/clang/*/lib/windows/clang_rt.builtins-x86_64.lib")
    if(NOT ASR_CLANG_BUILTINS)
        message(FATAL_ERROR "clang_rt.builtins-x86_64.lib not found next to ${CMAKE_CXX_COMPILER}")
    endif()
    list(GET ASR_CLANG_BUILTINS 0 ASR_CLANG_BUILTINS)
    target_link_libraries(asr_core PUBLIC "${ASR_CLANG_BUILTINS}")
endif()
include(src/engine/modules.cmake)

# The entity system itself, and nothing else: registry, spatial cells, the
# snapshot boundary, deterministic batching, the worker command buffer. No game
# vocabulary, no rendering, no window. Header-only, so it is what it says it is.
add_library(asr_ecs INTERFACE)
target_include_directories(asr_ecs INTERFACE src)
target_link_libraries(asr_ecs INTERFACE asr_core EnTT::EnTT)

# Render systems that need no GPU: the ones that read entities and produce what
# a renderer will draw. Separate from asr_engine_render because deciding what a
# frame contains is not the same job as putting it on a card, and because this
# half has to build and be tested without a window.
add_library(asr_render_systems STATIC
        src/engine/render/systems/instance_gather.cpp
        src/engine/render/systems/level_select.cpp
        src/engine/render/systems/frustum_cull.cpp
        src/engine/render/systems/terrain_gather.cpp
        src/engine/render/systems/cluster_draws.cpp
        src/engine/render/systems/source_cluster_draws.cpp
        src/engine/render/systems/instance_hierarchy_select.cpp)
target_include_directories(asr_render_systems PUBLIC src)
target_link_libraries(asr_render_systems PUBLIC asr_ecs asr_geometry asr_representation PRIVATE asr_warnings)

# Reusable CPU geometry/reconstruction: no game, window or GPU dependency.
add_library(asr_geometry STATIC src/engine/geometry/smart_terrain_mesh.cpp)
target_include_directories(asr_geometry PUBLIC src)
target_link_libraries(asr_geometry PUBLIC asr_virtual_geometry PRIVATE asr_warnings)

# ---------------------------------------------------------------------------
# content - declarative definitions and their loader/validator.
# ---------------------------------------------------------------------------
add_library(asr_content STATIC
        src/game/content/defs.cpp
        src/game/content/content_db.cpp
        src/game/content/ground_materials.cpp)
target_include_directories(asr_content PUBLIC src)
target_link_libraries(asr_content PUBLIC asr_core PRIVATE nlohmann_json asr_warnings)

# ---------------------------------------------------------------------------
# generation - terrain, resources, hearth placement.
# ---------------------------------------------------------------------------
add_library(asr_generation STATIC
        src/game/generation/hybrid_terrain.cpp
        src/game/generation/terrain_foundation.cpp
        src/game/generation/world_domain.cpp
        src/game/generation/world_scale_policy.cpp
        src/game/generation/world_macro.cpp
        src/game/generation/land_coverage.cpp
        src/game/generation/world_noise.cpp
        src/game/generation/world_layers.cpp
        src/game/generation/world_brush.cpp
        src/game/generation/world_layout.cpp
        src/game/generation/world_compose.cpp
        src/game/generation/world_sketch.cpp
        src/game/generation/world_import.cpp
        src/game/generation/world_procedural.cpp
        src/game/generation/world_map_gen.cpp)
target_include_directories(asr_generation PUBLIC src)
target_compile_definitions(asr_generation PRIVATE ASR_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(asr_generation PUBLIC asr_core asr_content asr_terrain_generator asr_biomes asr_environment EnTT::EnTT
        PRIVATE asr_world_source nlohmann_json asr_warnings)

# ---------------------------------------------------------------------------
# world - the ground as geometry: the height field, chunk meshes, cliffs.
# Continuous world coordinates; chunks are storage and streaming, not borders.
# ---------------------------------------------------------------------------
add_library(asr_world STATIC
        src/game/world/world_builder.cpp
        src/game/world/surface_reconstruction.cpp
        src/game/world/scene_placement.cpp
        src/game/world/edit_layer.cpp
        src/game/world/terrain_brush.cpp
        src/game/world/height_field.cpp
        src/game/world/soil.cpp
        src/game/world/terrain_mesh.cpp
        src/game/world/terrain_grid.cpp
        src/game/world/terrain_lod.cpp
        src/game/world/terrain_config.cpp
        src/game/world/terrain_plan.cpp
        src/game/world/terrain_seams.cpp
        src/game/world/terrain_detail.cpp
        src/game/world/ring_mesh.cpp
        src/game/world/tile_mesh.cpp
        src/game/world/climate_field.cpp
        src/game/world/terrain_streaming/base_tile_baker.cpp
        src/game/world/terrain_streaming/baked_page_cache.cpp
        src/game/world/terrain_streaming/graph_carve.cpp
        src/game/world/terrain_streaming/hydrology_builder.cpp
        src/game/world/terrain_streaming/hydrology_selection.cpp
        src/game/world/terrain_streaming/page_ground.cpp
        src/game/world/terrain_streaming/page_store.cpp
        src/game/world/terrain_streaming/hydrology_cache.cpp
        src/game/world/terrain_streaming/hydrology_graph.cpp
        src/game/world/terrain_streaming/water_tile.cpp
        src/game/world/terrain_streaming/tile_cache.cpp
        src/game/world/terrain_streaming/worker_pool.cpp
        src/game/world/terrain_streaming/worker_runtime.cpp
        src/game/world/spatial.cpp
        src/game/world/navmesh.cpp
        src/game/world/macro.cpp
        src/game/environment/world_environment.cpp
        src/game/environment/natural_zones.cpp)
target_include_directories(asr_world PUBLIC src)
target_sources(asr_world PRIVATE src/game/world/scene_scatter.cpp)
target_sources(asr_world PRIVATE src/game/world/scene_entities.cpp)
target_sources(asr_world PRIVATE src/game/world/terrain_source.cpp)
target_sources(asr_world PRIVATE src/game/world/terrain_source_tree.cpp)
# The persistent delta: the world's history over its generated base, saved
# chunk by chunk under the world root (engine/world_store).
target_sources(asr_world PRIVATE src/game/world/world_delta.cpp src/game/world/world_delta_codec.cpp
        src/game/world/world_saves.cpp src/game/world/world_tools.cpp)
target_link_libraries(asr_world PUBLIC asr_core asr_generation asr_geometry asr_render_systems asr_environment
        PRIVATE nlohmann_json asr_warnings)
target_link_libraries(asr_world PUBLIC asr_world_store)

# ---------------------------------------------------------------------------
# simulation - the headless world. Knows nothing about rendering or input.
# game/work is a separate work pipeline; it reads world/ECS state but is not an
# ECS system and is not part of the actor tick scheduler.
# ---------------------------------------------------------------------------
# The Campfire simulation (asr_simulation) and its sim_runner were removed with the
# legacy client: the game's simulation is lr_sim below.
endif() # NOT LR_SIM_ONLY

# ---------------------------------------------------------------------------
# lr_sim - the LivelyRealms life-sim core (doc/design/LR_CORE_SPEC_v0.1.md):
# characters, 4-layer AI (Utility -> HTN -> GOAP -> FSM), controllers. Headless,
# deterministic from seed + command log; depends on nothing but the JSON header.
# ---------------------------------------------------------------------------
# LR-156: Campfire's terrain steps (geology, droplets, talus): pure functions, no GPU.
# The sim makes its relief with them.
add_library(lr_terrain_gen STATIC src/sim/terrain_gen.cpp)
target_include_directories(lr_terrain_gen PUBLIC src)
# LR-364: the core's world - tectonics, erosion, climate, water, biomes, soils (doc/design/core_worldgen.md)
add_library(lr_core_world STATIC src/core/world/landform.cpp src/core/world/environment.cpp)
target_include_directories(lr_core_world PUBLIC src)
target_link_libraries(lr_core_world PUBLIC lr_terrain_gen)

# LR-378: the living landscape (src/landscape): relief, rivers and lakes, ecology fields, trails and
# every object on the ground, from a seed. Independent of the sim: stdlib, terrain_gen and json.
add_library(lr_landscape STATIC src/landscape/landscape.cpp src/landscape/hydrology.cpp
        src/landscape/trails.cpp src/landscape/scatter.cpp src/landscape/settings_json.cpp)
target_include_directories(lr_landscape PUBLIC src)
target_link_libraries(lr_landscape PUBLIC lr_terrain_gen nlohmann_json PRIVATE asr_warnings)
# the landscape over the core's continent, tile by tile (the view server's land for the UE client)
add_library(lr_landscape_core STATIC src/landscape/core_land.cpp)
target_include_directories(lr_landscape_core PUBLIC src)
target_link_libraries(lr_landscape_core PUBLIC lr_landscape lr_core_world PRIVATE asr_warnings)
add_executable(lr_landscape_tool src/landscape/tool/main.cpp)
set_target_properties(lr_landscape_tool PROPERTIES OUTPUT_NAME lr_landscape)
target_link_libraries(lr_landscape_tool PRIVATE lr_landscape asr_warnings)
target_compile_definitions(lr_landscape_tool PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

add_library(lr_sim STATIC
        src/sim/history/histgen.cpp
        src/sim/relief.cpp
        src/sim/world_fields.cpp
        src/sim/underground.cpp
        src/sim/cave_gen.cpp
        src/sim/under_works.cpp
        src/sim/collapse.cpp
        src/sim/underground_dig.cpp
        src/sim/under_nav.cpp
        src/sim/world_reactions.cpp
        src/sim/elementals.cpp
        src/sim/firefight.cpp
        src/sim/rules.cpp
        src/sim/content.cpp
        src/sim/expansion.cpp
        src/sim/backstory.cpp
        src/sim/charcreate.cpp
        src/sim/trade.cpp
        src/sim/player_asks.cpp
        src/sim/ask_answers.cpp
        src/sim/orders.cpp
        src/sim/ambitions.cpp
        src/sim/outings.cpp
        src/sim/apprentice.cpp
        src/sim/duties.cpp
        src/sim/scenario.cpp
        src/sim/taming.cpp
        src/sim/messengers.cpp
        src/sim/transport.cpp
        src/sim/collide.cpp
        src/sim/act_info.cpp
        src/sim/consequences.cpp
        src/sim/dialogue_gen.cpp
        src/sim/dialogue_rules.cpp
        src/sim/rumor_noise.cpp
        src/sim/rumors.cpp
        src/sim/fate.cpp
        src/sim/world_events.cpp
        src/sim/dialogue_say.cpp
        src/sim/reactions.cpp
        src/sim/topic_marks.cpp
        src/sim/news.cpp
        src/sim/memory_talk.cpp
        src/sim/lore.cpp
        src/sim/ambient.cpp
        src/sim/llm_dialogue.cpp
        src/sim/amends.cpp
        src/sim/speech_feed.cpp
        src/sim/justice.cpp
        src/sim/facts.cpp
        src/sim/village_life.cpp
        src/sim/magic.cpp
        src/sim/magic_society.cpp
        src/sim/culture.cpp
        src/sim/pantheon.cpp
        src/sim/rites.cpp
        src/sim/species.cpp
        src/sim/bestiary.cpp
        src/sim/stats.cpp
        src/sim/stamina.cpp
        src/sim/combat_show.cpp
        src/sim/act_check.cpp
        src/sim/realm.cpp
        src/sim/worldmap.cpp
        src/sim/memory_budget.cpp
        src/sim/dialogue_memory.cpp
        src/sim/dialogue_corpus.cpp
        src/sim/gear.cpp
        src/sim/regional.cpp
        src/sim/validate.cpp
        src/sim/character.cpp
        src/sim/world.cpp
        src/sim/worldgen.cpp
        src/sim/village_plan.cpp
        src/sim/structure_plan.cpp
        src/sim/rooms.cpp
        src/sim/governance.cpp
        src/sim/ways.cpp   # LR-287: orders from components, the start out of the back-story
        src/sim/succession.cpp
        src/sim/ai_eval.cpp
        src/sim/factors.cpp
        src/sim/influences.cpp
        src/sim/bt.cpp
        src/sim/taste.cpp
        src/sim/impressions.cpp
        src/sim/animals.cpp
        src/sim/farming.cpp
        src/sim/balance.cpp
        src/sim/weather.cpp
        src/sim/care.cpp
        src/sim/ai_utility.cpp
        src/sim/ai_htn.cpp
        src/sim/ai_goap.cpp
        src/sim/ai_mind.cpp
        src/sim/ai_control.cpp
        src/sim/loc.cpp
        src/sim/loc_gen.cpp
        src/sim/combat_bridge.cpp
        src/sim/wounds.cpp
        src/sim/aftermath.cpp
        src/sim/group_combat.cpp
        src/sim/captivity.cpp
        src/sim/tones.cpp
        src/sim/social_chain.cpp
        src/sim/talk_circle.cpp
        src/sim/ai_report.cpp
        src/sim/expr.cpp
        src/sim/formulas.cpp
        src/sim/char_expr.cpp
        src/sim/data_fs.cpp
        src/sim/world_modules.cpp
        src/sim/templates.cpp
        src/sim/craft/craft_data.cpp
        src/sim/craft/craft.cpp
        src/sim/craft/craft_chain.cpp
        src/sim/craft/craft_validate.cpp
        src/sim/craft/craft_state.cpp
        src/sim/craft/craft_magic.cpp
        src/sim/craft/mixture.cpp            # LR-282
        src/sim/craft/parts_data.cpp
        src/sim/craft/assembly.cpp
        src/sim/craft/combat_profile.cpp
        src/sim/craft/transform.cpp
        src/sim/craft/salvage.cpp            # LR-283
        src/sim/craft_sim.cpp
        src/sim/craft_parts_name.cpp
        src/sim/craft/part_recipe.cpp        # LR-281
        src/sim/craft_parts_sim.cpp          # LR-281
        src/sim/alchemy.cpp
        src/sim/building.cpp
        src/sim/need_tiers.cpp
        src/sim/caravan.cpp
        src/sim/nature.cpp)
target_include_directories(lr_sim PUBLIC src)
target_link_libraries(lr_sim PUBLIC nlohmann_json lr_combat lr_terrain_gen lr_core_world PRIVATE asr_warnings)

# lr_combat - combat core (gdd/combat/COMBAT_CORE_SPEC_v0.1.md): a port of
# the combat_sim.py prototype, numbers from content/combat/*.json, deterministic
# per seed, output is an event stream (no rendering).
add_library(lr_combat STATIC
        src/sim/combat/combat_data.cpp
        src/sim/combat/combat.cpp
        src/sim/combat/combat_anim.cpp
        src/sim/combat/combat_lod.cpp)
target_include_directories(lr_combat PUBLIC src)
target_link_libraries(lr_combat PUBLIC nlohmann_json PRIVATE asr_warnings)

add_executable(lr_combat_tables src/sim/combat/tool/combat_tables.cpp)
target_link_libraries(lr_combat_tables PRIVATE lr_combat asr_warnings)
target_compile_definitions(lr_combat_tables PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

add_executable(lr_craft_report src/sim/craft/tool/craft_report.cpp)
target_link_libraries(lr_craft_report PRIVATE lr_sim asr_warnings)
target_compile_definitions(lr_craft_report PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

# LR-238: the history generator follows the Python reference float op by float op:
# no fused multiply-add (the same digest on every compiler and CPU).
if(NOT MSVC OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    if(MSVC)
        set_source_files_properties(src/sim/history/histgen.cpp PROPERTIES COMPILE_OPTIONS "/clang:-ffp-contract=off")
    else()
        set_source_files_properties(src/sim/history/histgen.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
    endif()
else()
    set_source_files_properties(src/sim/history/histgen.cpp PROPERTIES COMPILE_OPTIONS "/fp:precise")
endif()

add_executable(lr_hist_runner src/sim/history/tool/hist_runner.cpp)   # LR-238
target_link_libraries(lr_hist_runner PRIVATE lr_sim asr_warnings)
target_compile_definitions(lr_hist_runner PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

add_executable(lr_sim_runner src/sim/runner/main.cpp)
target_link_libraries(lr_sim_runner PRIVATE lr_sim asr_warnings)
target_compile_definitions(lr_sim_runner PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

# lr_sim_view - watch and play the life-sim in a browser (local HTTP page,
# placeholder visuals until the sim moves into the game client).
if(WIN32)
    add_executable(lr_sim_view tools/sim_view/main.cpp)
    target_link_libraries(lr_sim_view PRIVATE lr_sim ws2_32 asr_warnings)
    target_compile_definitions(lr_sim_view PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
endif()

# AL-95: the 2D client (gdd/ui/client_2d): src/client2d reads the sim (snapshot ->
# 1 m cells, people), lr_game_2d serves the page tools/game_2d/web. Windows and Linux.
add_library(lr_client2d STATIC src/client2d/grid2d.cpp src/client2d/view2d.cpp src/client2d/acts2d.cpp src/client2d/talk2d.cpp src/client2d/duties2d.cpp src/client2d/llm2d.cpp
            src/client2d/session2d.cpp src/client2d/craft2d.cpp
            src/client2d/build2d.cpp)
target_include_directories(lr_client2d PUBLIC src)
target_link_libraries(lr_client2d PUBLIC lr_sim PRIVATE asr_warnings)
target_sources(lr_client2d PRIVATE src/client2d/sheet2d.cpp)   # AL-100: the character sheet
target_sources(lr_client2d PRIVATE src/client2d/culture2d.cpp) # LR-155: culture and faith, inspect
target_sources(lr_client2d PRIVATE src/client2d/nature_place.cpp src/client2d/nature_src.cpp)   # LR-201: the land's nature placed for the window and the sim
target_sources(lr_client2d PRIVATE src/client2d/sky2d.cpp)     # AL-110: light, shadows, weather
target_sources(lr_client2d PRIVATE src/client2d/settle2d.cpp)  # LR-186: the settlement window
target_sources(lr_client2d PRIVATE src/client2d/control2d.cpp) # LR-195: the camera's mode, the hero's pace
target_sources(lr_client2d PRIVATE src/client2d/farm2d.cpp)   # AL-112: fields and gardens
target_sources(lr_client2d PRIVATE src/client2d/worldmap2d.cpp)   # LR-153: the world map
target_sources(lr_client2d PRIVATE src/client2d/relief2d.cpp) # LR-156: heights and cliffs
target_sources(lr_client2d PRIVATE src/client2d/theme2d.cpp)  # LR-177: culture themes
target_sources(lr_client2d PRIVATE src/client2d/lobby2d.cpp)  # LR-160: the players of a multiplayer game
target_sources(lr_client2d PRIVATE src/client2d/build3d.cpp) # LR-242: procedural 3D houses
target_sources(lr_client2d PRIVATE src/client2d/pawn3d.cpp) # LR-250: 3D pawns as pixel art
target_sources(lr_client2d PRIVATE src/client2d/decor3d.cpp) # LR-265: procedural nature baked to pixels
target_sources(lr_client2d PRIVATE src/client2d/interior2d.cpp) # LR-303: entering an enclosed space
target_sources(lr_client2d PRIVATE src/client2d/ascii2d.cpp) # LR-362: the ASCII client
target_sources(lr_client2d PRIVATE src/client2d/under3d.cpp) # LR-311: the underground drawn (voxels -> pixel art)
add_executable(lr_under_probe tools/under_probe/main.cpp)   # LR-311: pictures of dug places, no window
target_link_libraries(lr_under_probe PRIVATE lr_client2d asr_warnings)
target_compile_definitions(lr_under_probe PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_sources(lr_client2d PRIVATE src/client2d/craft3d.cpp) # LR-279: items made of parts baked to pixels
# LR-298: the prompts for the talk model's fine-tuning (tools/llm/README.md)
add_executable(lr_llm_dataset tools/llm/llm_dataset.cpp)
target_link_libraries(lr_llm_dataset PRIVATE lr_client2d asr_warnings)
target_compile_definitions(lr_llm_dataset PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
# LR-340: the player's talks with the live dialogue model, headless (curl; tools/llm/README.md)
add_executable(lr_llm_talk tools/llm/llm_talk.cpp)
target_link_libraries(lr_llm_talk PRIVATE lr_client2d asr_warnings)
target_compile_definitions(lr_llm_talk PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
# LR-363 (U1): the view protocol for the UE client (src/view: view_proto.hpp is header-only, read by LRBridge)
add_library(lr_view STATIC src/view/view_server.cpp)
target_include_directories(lr_view PUBLIC src)
target_link_libraries(lr_view PUBLIC lr_client2d lr_landscape_core PRIVATE asr_warnings)
add_executable(lr_game_2d tools/game_2d/main.cpp tools/game_2d/net2d.cpp tools/game_2d/llm_net.cpp)   # LR-160: net2d - the client side of multiplayer; LR-298: llm_net
target_link_libraries(lr_game_2d PRIVATE lr_client2d lr_view asr_warnings)
if(WIN32)
    target_link_libraries(lr_game_2d PRIVATE ws2_32 winhttp)
endif()
target_compile_definitions(lr_game_2d PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_include_directories(lr_game_2d PRIVATE tools/game_2d)
# LR-203: the LPC sheets, our own layers (lpc_own.py) and codex's (char_art/build.py) are not in git; a copy that
# never ran lpc_fetch.py drew nymphs, satyrs, centaurs, orcs with the old figures. On Windows the build fetches them.
# LR-203 (user): the sheets are now in git (assets_local/lpc, plain files), so the fetch is off by default.
option(LR_LPC_FETCH "run tools/game_2d/lpc_fetch.py when assets_local/lpc lacks sheets" OFF)
if(LR_LPC_FETCH)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        set(LR_LPC_STAMP "${CMAKE_BINARY_DIR}/lpc_assets.stamp")
        add_custom_command(OUTPUT "${LR_LPC_STAMP}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/game_2d/lpc_assets_step.py" "${LR_LPC_STAMP}"
            DEPENDS "${CMAKE_SOURCE_DIR}/content/sprites_2d/lpc2d.json" "${CMAKE_SOURCE_DIR}/tools/game_2d/lpc_own.py"
                    "${CMAKE_SOURCE_DIR}/tools/game_2d/lpc_fetch.py" "${CMAKE_SOURCE_DIR}/tools/content_gen/char_art/build.py"
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" COMMENT "LPC sheets and own layers (lpc_fetch.py)" VERBATIM)
        add_custom_target(lr_lpc_assets DEPENDS "${LR_LPC_STAMP}")
        add_dependencies(lr_game_2d lr_lpc_assets)
    endif()
endif()

if(NOT LR_SIM_ONLY)
# ---------------------------------------------------------------------------
# tools - content validator.
# ---------------------------------------------------------------------------
# terrain_lint - looks for the marks the generator leaves on its own work:
# steps that should be slopes, patterns that line up with the axes, rivers drawn
# as dashed lines, levels of detail that disagree.
add_executable(terrain_lint tools/terrain_lint.cpp)
target_link_libraries(terrain_lint PRIVATE asr_world asr_warnings)

# world_root_inspect - what a world root holds on disk: chunks, revisions,
# blocks, journals, and whether each file is the one its manifest names.
add_executable(world_root_inspect tools/world_root_inspect.cpp)
target_link_libraries(world_root_inspect PRIVATE asr_world asr_warnings)

# world_load_probe - what opening a world costs, pass by pass: generation,
# the snapshot, the prebake of pages.
add_executable(worldtool tools/worldtool.cpp)
target_link_libraries(worldtool PRIVATE asr_world_source asr_biomes asr_warnings)

add_executable(world_load_probe tools/world_load_probe.cpp)
target_link_libraries(world_load_probe PRIVATE asr_world asr_generation asr_world_source asr_warnings)

add_executable(terrain_resolution_probe tools/terrain_resolution_probe.cpp)
target_link_libraries(terrain_resolution_probe PRIVATE asr_world nlohmann_json asr_warnings)

add_executable(terrain_subdivision_probe tools/terrain_subdivision_probe.cpp)
target_link_libraries(terrain_subdivision_probe PRIVATE asr_world nlohmann_json asr_warnings)

# lake_edge_probe - counts lake water that ends over lower ground (a lake
# hanging in the air) in the baked pages of every lake the graph holds.
add_executable(lake_edge_probe tools/lake_edge_probe.cpp)
target_link_libraries(lake_edge_probe PRIVATE asr_world asr_warnings)

# reach_probe - one river's course, head and banks, point by point.
add_executable(reach_probe tools/reach_probe.cpp)
target_link_libraries(reach_probe PRIVATE asr_world asr_warnings)

add_executable(terrain_feature_probe tools/terrain_feature_probe.cpp)
target_link_libraries(terrain_feature_probe PRIVATE asr_world nlohmann_json asr_warnings)

add_executable(hybrid_terrain_probe tools/hybrid_terrain_probe.cpp)
target_link_libraries(hybrid_terrain_probe PRIVATE asr_world nlohmann_json asr_warnings)

add_executable(mountain_shape_probe tools/mountain_shape_probe.cpp)
target_link_libraries(mountain_shape_probe PRIVATE asr_world nlohmann_json asr_warnings)

add_executable(world_scale_policy_probe tools/world_scale_policy_probe.cpp)
target_link_libraries(world_scale_policy_probe PRIVATE asr_generation nlohmann_json asr_warnings)

add_executable(world_scale_probe tools/world_scale_probe.cpp)
target_link_libraries(world_scale_probe PRIVATE asr_world asr_generation nlohmann_json asr_warnings)

# scene_model_clusters - the offline half of virtual geometry for props:
# reads the meshes prepare_scene_models.py wrote and puts a cluster DAG beside
# each one. See doc/reports/vg_step_3.
add_executable(scene_model_clusters tools/scene_model_clusters.cpp)
target_link_libraries(scene_model_clusters PRIVATE asr_geometry nlohmann_json asr_warnings)

# model_simplify - reduces the downloaded source models (trees, shrubs, ground
# plants, deadwood, rocks) to per-role triangle budgets: solid parts by edge
# collapse, scattered leaves/needles/blades by per-piece reduction and thinning
# with coverage-matched growth. See doc/DECISIONS.md D168.
# A build tree configured FETCHCONTENT_FULLY_DISCONNECTED without a populated
# meshoptimizer simply has no model_simplify; nothing else depends on it.
if(TARGET meshoptimizer)
    add_executable(model_simplify tools/model_simplify.cpp)
    target_link_libraries(model_simplify PRIVATE meshoptimizer nlohmann_json asr_warnings)
else()
    message(STATUS "meshoptimizer not populated: model_simplify is not built")
endif()

# impostor_bake - the impostor rasterizer of prepare_scene_models.py and the
# depth code of bake_impostor_depth.py, natively and byte-identical; driven by
# tools/bake_model_impostors.py. No dependencies.
add_executable(impostor_bake tools/impostor_bake.cpp)
target_link_libraries(impostor_bake PRIVATE asr_warnings)

# environment_probe - what the procedural environment makes of a world:
# zones, features, masks, ground moved, and whether it is deterministic.
add_executable(feature_forms tools/feature_forms.cpp)
target_link_libraries(feature_forms PRIVATE asr_environment asr_warnings)

add_executable(environment_probe tools/environment_probe.cpp)
target_link_libraries(environment_probe PRIVATE asr_world asr_generation asr_environment asr_warnings)

# ---------------------------------------------------------------------------
# client - SDL3 top-down renderer. Optional; the simulation never links it.
# ---------------------------------------------------------------------------
if(ASR_BUILD_CLIENT OR ASR_BUILD_ENGINE_EDITOR)
    include(FetchContent)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG release-3.2.8
            GIT_SHALLOW TRUE
            EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(SDL3)

    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(SDLIMAGE_TESTS OFF CACHE BOOL "" FORCE)
    set(SDLIMAGE_SAMPLES OFF CACHE BOOL "" FORCE)
    set(SDLIMAGE_AVIF OFF CACHE BOOL "" FORCE)
    set(SDLIMAGE_AVIF_SAVE OFF CACHE BOOL "" FORCE)
    set(SDLIMAGE_JXL OFF CACHE BOOL "" FORCE)
    set(SDLIMAGE_LIBTIFF OFF CACHE BOOL "" FORCE)
    set(SDLIMAGE_WEBP OFF CACHE BOOL "" FORCE)
    # Packed RG16 depth must bypass platform premultiplication/color management.
    set(SDLIMAGE_BACKEND_STB ON CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3_image
            GIT_REPOSITORY https://github.com/libsdl-org/SDL_image.git
            GIT_TAG release-3.2.4
            GIT_SHALLOW TRUE
            EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(SDL3_image)

    # LR-194: the client draws through its own layer on SDL_GPU (tools/game_2d/native/gpu2d.*): every source
    # of lr_game_2d gets gpu2d_redirect.hpp first, so its SDL_Render* calls land there; gpu2d.cpp itself not.
    function(lr_game_2d_gpu)
        set(redir ${CMAKE_SOURCE_DIR}/tools/game_2d/native/gpu2d_redirect.hpp)
        add_library(lr_gpu2d STATIC ${CMAKE_SOURCE_DIR}/tools/game_2d/native/gpu2d.cpp)
        target_compile_definitions(lr_gpu2d PRIVATE G2_IMPL)
        target_link_libraries(lr_gpu2d PUBLIC SDL3::SDL3-static)
        # lr_gpu2d_check: the layer against SDL's own renderer, headless (needs a Vulkan device)
        add_executable(lr_gpu2d_check ${CMAKE_SOURCE_DIR}/tools/game_2d/native/gpu2d_check.cpp)
        target_link_libraries(lr_gpu2d_check PRIVATE lr_gpu2d)
        target_link_libraries(lr_game_2d PRIVATE lr_gpu2d)
        foreach(t lr_game_2d lr_gpu2d_check)
            if(MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
                target_compile_options(${t} PRIVATE "/FI${redir}")
            else()
                target_compile_options(${t} PRIVATE "SHELL:-include ${redir}")
            endif()
        endforeach()
    endfunction()
    add_library(asr_engine_gui STATIC src/engine/ui/ui.cpp src/engine/ui/font.cpp src/engine/editor/module_panel.cpp
            src/engine/ui/profiler_window.cpp)
    target_include_directories(asr_engine_gui PUBLIC src)
    # stb_truetype, vendored like the JSON reader (third_party/stb).
    target_include_directories(asr_engine_gui PRIVATE ${CMAKE_SOURCE_DIR}/third_party)
    target_link_libraries(asr_engine_gui PUBLIC asr_core asr_representation asr_terrain_generator
            asr_virtual_geometry SDL3::SDL3-static PRIVATE asr_warnings)
    add_library(RealSimEngine::Gui ALIAS asr_engine_gui)
    # AL-94: the 2D client in its own window (tools/game_2d/native): SDL3's GPU renderer (D3D12)
    # and the engine's interface; --web keeps the page. The sim-only tree builds the server alone.
    target_sources(lr_game_2d PRIVATE tools/game_2d/native/window2d.cpp tools/game_2d/native/pixels2d.cpp tools/game_2d/native/figure2d.cpp tools/game_2d/native/lpc2d.cpp
            tools/game_2d/native/screens2d.cpp tools/game_2d/native/menu2d_view.cpp tools/game_2d/native/talk2d_view.cpp tools/game_2d/native/sheet2d_view.cpp tools/game_2d/native/dynasty2d_view.cpp tools/game_2d/native/duties2d_view.cpp tools/game_2d/native/culture2d_view.cpp tools/game_2d/native/hud2d_view.cpp tools/game_2d/native/settle2d_view.cpp
            tools/game_2d/native/worldmap2d_view.cpp
            tools/game_2d/native/craft2d_view.cpp tools/game_2d/native/build2d_view.cpp tools/game_2d/native/atmos2d.cpp
            tools/game_2d/native/create2d_view.cpp tools/game_2d/native/fight2d.cpp tools/game_2d/native/settings2d_view.cpp
            src/engine/ui/ui.cpp src/engine/ui/font.cpp)
    lr_game_2d_gpu()
    target_include_directories(lr_game_2d PRIVATE tools/game_2d src ${CMAKE_SOURCE_DIR}/third_party)
    target_link_libraries(lr_game_2d PRIVATE SDL3::SDL3-static SDL3_image::SDL3_image-static)
    target_compile_definitions(lr_game_2d PRIVATE LR_GAME2D_NATIVE=1)
    if(WIN32)
        set_target_properties(lr_game_2d PROPERTIES WIN32_EXECUTABLE ON)   # no console window
        target_link_options(lr_game_2d PRIVATE /ENTRY:mainCRTStartup)
    endif()
    if(ASR_BUILD_CLIENT OR (ASR_BUILD_ENGINE_EDITOR AND ASR_ENGINE_EDITOR_GPU))
        include(src/engine/gpu_modules.cmake)
    endif()
    if(ASR_BUILD_ENGINE_EDITOR)
        add_executable(realsim_editor src/engine/editor/main.cpp)
        target_link_libraries(realsim_editor PRIVATE asr_engine_gui
                SDL3_image::SDL3_image-static nlohmann_json asr_warnings)
        target_compile_definitions(realsim_editor PRIVATE ASR_ENGINE_EDITOR_GPU=$<BOOL:${ASR_ENGINE_EDITOR_GPU}>)
        if(ASR_ENGINE_EDITOR_GPU)
            target_link_libraries(realsim_editor PRIVATE asr_engine_viewport)
        endif()
    endif()
endif()

if(ASR_BUILD_CLIENT)
    # This game's passes. They know what ground is made of and what grass is; the
    # engine does not, which is the whole point of the split.
    add_library(asr_game_render STATIC
            src/game/render/world_renderer.cpp
            src/game/render/pass_ids.cpp
            src/game/render/grass_cull.cpp
            src/game/render/passes/terrain_pass.cpp
            src/game/render/passes/foliage_pass.cpp
            src/game/render/passes/far_trees_pass.cpp
            src/game/render/passes/water_pass.cpp
            src/game/render/passes/weather_pass.cpp
            src/game/render/passes/hold_pass.cpp
            src/game/render/passes/sketch_pass.cpp
            src/game/render/passes/highlight_pass.cpp
            src/game/render/passes/sky_pass.cpp src/game/render/passes/frustum_pass.cpp
            src/game/render/passes/menu_pass.cpp
            src/game/render/passes/sprite_pass.cpp
            src/game/client/explore_menu.cpp src/game/client/graphics_panel.cpp
            src/game/client/world_editor.cpp src/game/client/world_editor_biomes.cpp
            src/game/render/calc/terrain_stream.cpp
            src/game/render/calc/terrain_collect.cpp
            src/game/render/climate_textures.cpp
            src/game/render/biome_textures.cpp
            src/game/render/height_page_atlas.cpp
            src/game/render/height_page_stream.cpp
            src/game/render/gpu_terrain.cpp
            src/game/render/terrain_material_cache.cpp
            src/game/render/calc/sprite_queue.cpp)
    target_include_directories(asr_game_render PUBLIC src)
    target_sources(asr_game_render PRIVATE src/game/render/passes/scene_models_pass.cpp
            src/game/render/shadow_clipmap.cpp src/game/render/forest_proxy_cache.cpp
            src/game/render/forest_hierarchy.cpp src/game/render/graphics_settings.cpp
            src/game/render/terrain_look.cpp
            src/game/render/character_model.cpp src/game/render/passes/character_pass.cpp
            src/game/client/character_controller.cpp src/game/client/hero_camera.cpp)
    if(ASR_ENABLE_PROFILING)
        target_sources(asr_game_render PRIVATE src/game/render/world_renderer_diagnostics.cpp)
    endif()
    target_link_libraries(asr_game_render PUBLIC asr_engine_render asr_world asr_camera asr_animation asr_virtual_geometry_gpu
            asr_impostors_gpu asr_world_source PRIVATE nlohmann_json asr_warnings)

    # asr_mesh_lab - UE Nanite's bake against our cluster DAG on the same meshes,
    # rendered on the CPU into PNGs and a table. No window, no GPU. Input comes
    # from tools/ue_nanite_reference.py (headless Unreal).
    add_executable(asr_mesh_lab tools/mesh_lab.cpp)
    target_link_libraries(asr_mesh_lab PRIVATE asr_geometry nlohmann_json
            SDL3::SDL3-static SDL3_image::SDL3_image-static asr_warnings)

    add_executable(asr_shader_check tools/shader_check.cpp)
    target_link_libraries(asr_shader_check PRIVATE SDL3::SDL3-static
            SDL3_shadercross::SDL3_shadercross-static asr_warnings)

    # water_edge_probe - where the drawn water fails to meet the drawn ground,
    # measured on the packed pages the renderer receives.
    add_executable(water_edge_probe tools/water_edge_probe.cpp)
    target_link_libraries(water_edge_probe PRIVATE asr_game_render asr_world asr_warnings)

    # The GPU profiler (tools/gpu_profile.py): a Vulkan layer that times any
    # Vulkan program from outside it. Nothing in the engine knows it exists.
    # Vulkan headers come with SDL; Metal has Instruments instead.
    if(NOT APPLE)
        add_library(lr_gpu_layer SHARED tools/gpu_profiler/lr_gpu_layer.cpp)
        target_include_directories(lr_gpu_layer PRIVATE "${sdl3_SOURCE_DIR}/src/video/khronos")
        set_target_properties(lr_gpu_layer PROPERTIES PREFIX "")
        file(GENERATE OUTPUT "$<TARGET_FILE_DIR:lr_gpu_layer>/VK_LAYER_LR_gpu_profile.json" CONTENT
"{
    \"file_format_version\": \"1.2.0\",
    \"layer\": {
        \"name\": \"VK_LAYER_LR_gpu_profile\",
        \"type\": \"GLOBAL\",
        \"library_path\": \"./$<TARGET_FILE_NAME:lr_gpu_layer>\",
        \"api_version\": \"1.3.0\",
        \"implementation_version\": \"1\",
        \"description\": \"LivelyRealms GPU profile: timestamps around every piece of GPU work, named after its shaders\"
    }
}
")
    endif()

    # Windows has no rpath: the vendored shader compiler's DLLs must sit next to
    # every exe that compiles shaders. dxil.dll is not linked, DXC loads it at
    # runtime to sign DXIL. (This used to hang on lr_client alone.)
    function(lr_copy_shader_runtime target)
        if(WIN32)
            add_custom_command(TARGET ${target} POST_BUILD
                    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                            $<TARGET_RUNTIME_DLLS:${target}> "$<TARGET_FILE_DIR:${target}>"
                    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                            "$<TARGET_FILE_DIR:dxcompiler>/dxil.dll" "$<TARGET_FILE_DIR:${target}>"
                    COMMAND_EXPAND_LISTS
                    VERBATIM)
        endif()
    endfunction()
    if(TARGET realsim_editor)
        lr_copy_shader_runtime(realsim_editor)
    endif()

    option(ASR_PREPARE_SCENE_MODELS "Prepare instanced nature models and impostors offline" ON)
    if(ASR_PREPARE_SCENE_MODELS)
        set(ASR_SCENE_PYTHON "" CACHE FILEPATH "Python with tools/scene_models_requirements.txt installed")
        if(NOT ASR_SCENE_PYTHON)
            if(EXISTS "${CMAKE_SOURCE_DIR}/.cache/terrain-reference-tools/bin/python")
                set(ASR_SCENE_PYTHON "${CMAKE_SOURCE_DIR}/.cache/terrain-reference-tools/bin/python")
            else()
                find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)
                set(ASR_SCENE_PYTHON "${Python3_EXECUTABLE}")
            endif()
        endif()
        set(SCENE_MODEL_ARCHIVE "${CMAKE_SOURCE_DIR}/assets/models/Stylized Nature MegaKit[Standard].zip")
        set(SCENE_MODEL_OUTPUT "${CMAKE_SOURCE_DIR}/assets/generated/scene_models")
        file(GLOB SCENE_UE_MARKER CONFIGURE_DEPENDS "${SCENE_MODEL_OUTPUT}/.ue-imported")
        if(SCENE_UE_MARKER)
            if(NOT EXISTS "${SCENE_MODEL_OUTPUT}/manifest.json")
                message(FATAL_ERROR "Activated UE resources have no manifest; rerun install_ue_assets.py")
            endif()
            add_custom_target(asr_scene_models DEPENDS "${SCENE_MODEL_OUTPUT}/manifest.json")
        else()
            add_custom_command(OUTPUT "${SCENE_MODEL_OUTPUT}/manifest.json"
                    COMMAND "${ASR_SCENE_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/prepare_scene_models.py"
                            --archive "${SCENE_MODEL_ARCHIVE}" --output "${SCENE_MODEL_OUTPUT}"
                    DEPENDS "${SCENE_MODEL_ARCHIVE}" "${CMAKE_SOURCE_DIR}/tools/prepare_scene_models.py"
                            "${CMAKE_SOURCE_DIR}/tools/mesh_lod.py"
                            "${CMAKE_SOURCE_DIR}/tools/scene_models_requirements.txt"
                    COMMENT "Preparing shared nature meshes and eight-view impostors (numpy/Pillow required)"
                    VERBATIM)
            add_custom_target(asr_scene_models DEPENDS "${SCENE_MODEL_OUTPUT}/manifest.json")
        endif()
        # The renderer consumes the cluster sidecars as content, not as an
        # optional developer experiment. Keep the offline DAG build behind the
        # mesh preparation step and use a stamp because the tool writes one
        # sidecar per model plus the two spatial grove shells.
        set(SCENE_CLUSTER_STAMP "${SCENE_MODEL_OUTPUT}/.cluster_sidecars.stamp")
        add_custom_command(OUTPUT "${SCENE_CLUSTER_STAMP}"
                COMMAND "$<TARGET_FILE:scene_model_clusters>" "${SCENE_MODEL_OUTPUT}"
                COMMAND "${CMAKE_COMMAND}" -E touch "${SCENE_CLUSTER_STAMP}"
                DEPENDS asr_scene_models scene_model_clusters "${SCENE_MODEL_OUTPUT}/manifest.json"
                COMMENT "Building per-model geometry DAGs and instance canopy sidecars"
                VERBATIM)
        add_custom_target(asr_scene_geometry DEPENDS "${SCENE_CLUSTER_STAMP}")
    endif()
endif()
endif() # NOT LR_SIM_ONLY

# ---------------------------------------------------------------------------
# tests
# ---------------------------------------------------------------------------
if(ASR_BUILD_TESTS)
    enable_testing()
    add_executable(lr_sim_tests tests/main.cpp tests/test_lr_sim.cpp tests/test_lr_sim_control.cpp
            tests/test_lr_sim_loc.cpp tests/test_lr_sim_loc_gen.cpp tests/test_lr_sim_content.cpp
            tests/test_lr_sim_farming.cpp tests/test_lr_sim_crafts.cpp
            tests/test_lr_sim_combat.cpp tests/test_lr_sim_captivity.cpp
            tests/test_lr_sim_craft.cpp tests/test_lr_sim_craft_parts.cpp tests/test_lr_sim_craft_combat.cpp tests/test_lr_sim_cuisine.cpp tests/test_lr_sim_worth.cpp tests/test_lr_sim_data.cpp tests/test_lr_sim_settings.cpp tests/test_lr_sim_stats.cpp tests/test_lr_sim_stamina.cpp tests/test_lr_sim_resources.cpp tests/test_lr_sim_alchemy.cpp
            tests/test_lr_sim_craft.cpp tests/test_lr_sim_craft_parts.cpp tests/test_lr_sim_craft_transform.cpp tests/test_lr_sim_craft_salvage.cpp tests/test_lr_sim_cuisine.cpp tests/test_lr_sim_worth.cpp tests/test_lr_sim_data.cpp tests/test_lr_sim_settings.cpp tests/test_lr_sim_stats.cpp tests/test_lr_sim_stamina.cpp tests/test_lr_sim_resources.cpp tests/test_lr_sim_alchemy.cpp
            tests/test_lr_sim_build.cpp tests/test_lr_sim_backstory.cpp tests/test_lr_sim_charcreate.cpp
            tests/test_lr_sim_collide.cpp tests/test_lr_sim_actinfo.cpp tests/test_lr_qa_al120.cpp tests/test_lr_scenarios.cpp tests/test_lr_sim_player_acts.cpp tests/test_lr_sim_reach.cpp
            tests/test_lr_sim_gear.cpp tests/test_lr_sim_regional.cpp tests/test_lr_sim_transport.cpp tests/test_lr_sim_boats.cpp tests/test_lr_sim_village.cpp tests/test_lr_sim_structures.cpp tests/test_lr_sim_rooms.cpp
            tests/test_lr_sim_consequences.cpp tests/test_lr_sim_dialogue_gen.cpp
            tests/test_lr_sim_dialogue_rules.cpp
            tests/test_lr_sim_rumor_noise.cpp tests/test_lr_sim_rumor_spread.cpp tests/test_lr_sim_rumors.cpp tests/test_lr_sim_fate.cpp tests/test_lr_sim_modules.cpp tests/test_lr_sim_dialogue_say.cpp tests/test_lr_sim_reactions.cpp tests/test_lr_sim_topic_marks.cpp
            tests/test_lr_sim_justice.cpp tests/test_lr_sim_facts.cpp
            tests/test_lr_sim_llm_dialogue.cpp
            tests/test_lr_sim_speech_feed.cpp tests/test_lr_sim_news.cpp tests/test_lr_sim_memory_talk.cpp tests/test_lr_sim_lore.cpp tests/test_lr_sim_amends.cpp tests/test_lr_sim_ambient.cpp tests/test_lr_sim_talk_circle.cpp tests/test_lr_sim_factors.cpp tests/test_lr_sim_influences.cpp tests/test_lr_sim_bt.cpp
            tests/test_lr_sim_village_life.cpp tests/test_lr_sim_memory_budget.cpp
            tests/test_lr_sim_realm.cpp
            tests/test_lr_sim_caravan.cpp
            tests/test_lr_sim_magic.cpp
            tests/test_lr_sim_magic_society.cpp
            tests/test_lr_sim_culture.cpp tests/test_lr_sim_peoples.cpp
            tests/test_lr_sim_rites.cpp
            tests/test_lr_sim_pantheon.cpp
            tests/test_lr_sim_ecology.cpp
            tests/test_lr_sim_social.cpp
            tests/test_lr_sim_dialogue_memory.cpp tests/test_lr_sim_dialogue_lines.cpp
            tests/test_lr_sim_trade.cpp tests/test_lr_sim_outings.cpp tests/test_lr_sim_orders.cpp tests/test_lr_sim_apprentice.cpp tests/test_lr_sim_duties.cpp tests/test_lr_sim_contracts.cpp tests/test_lr_sim_taming.cpp tests/test_lr_sim_ambitions.cpp tests/test_lr_sim_answers.cpp tests/test_lr_sim_species.cpp
            tests/test_lr_sim_dialogue_corpus.cpp tests/test_lr_client2d.cpp
            tests/test_lr_client2d_talk.cpp tests/test_lr_client2d_session.cpp tests/test_lr_client2d_net.cpp
            tests/test_lr_client2d_craft.cpp tests/test_lr_client2d_interior.cpp
            tests/test_lr_build2d.cpp
            tests/test_lr_sim_fields.cpp tests/test_lr_sim_reactions.cpp tests/test_lr_sim_elementals.cpp
            tests/test_lr_sim_relief_firefight.cpp)
    target_sources(lr_sim_tests PRIVATE tests/test_lr_client2d_sheet.cpp)   # AL-100
    target_sources(lr_sim_tests PRIVATE tests/test_lr_client2d_culture.cpp) # LR-155
    target_sources(lr_sim_tests PRIVATE tests/test_lr_client2d_theme.cpp)   # LR-177
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_governance.cpp)   # LR-186
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_acts_lr328.cpp)   # LR-328
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_ways.cpp)   # LR-287
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_succession.cpp)   # LR-188
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_history.cpp)      # LR-238
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_underground.cpp)  # LR-306
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_collapse.cpp)     # LR-307
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_dig.cpp)          # LR-308
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_under_nav.cpp)    # LR-309
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_caves.cpp)        # LR-310
    target_sources(lr_sim_tests PRIVATE tests/test_lr_client2d_control.cpp)   # LR-195
    target_sources(lr_sim_tests PRIVATE tests/test_lr_client2d_worldmap.cpp)   # LR-153
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_bestiary.cpp)   # LR-170
    target_sources(lr_sim_tests PRIVATE tests/test_lr_client2d_sky.cpp)     # AL-110
    target_sources(lr_sim_tests PRIVATE tests/test_lr_client2d_ascii.cpp)   # LR-362
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_nature.cpp)       # LR-200
    target_sources(lr_sim_tests PRIVATE tests/test_lr_survival.cpp)         # LR-212..217
    target_sources(lr_sim_tests PRIVATE tests/test_lr_balance.cpp)          # LR-237/LR-218
    target_sources(lr_sim_tests PRIVATE tests/test_lr_ranged.cpp)           # LR-234
    target_sources(lr_sim_tests PRIVATE tests/test_lr_client2d_crops.cpp)   # AL-112
    target_sources(lr_sim_tests PRIVATE tests/test_lr_client2d_relief.cpp tests/test_lr_sim_terrain_gen.cpp tests/test_lr_core_world.cpp)  # LR-156, LR-364
    target_sources(lr_sim_tests PRIVATE tests/test_lr_need_tiers.cpp)       # LR-140
    target_sources(lr_sim_tests PRIVATE tests/test_lr_build3d.cpp)          # LR-242
    target_sources(lr_sim_tests PRIVATE tests/test_lr_pawn3d.cpp)           # LR-250
    target_sources(lr_sim_tests PRIVATE tests/test_lr_decor3d.cpp)          # LR-265
    target_sources(lr_sim_tests PRIVATE tests/test_lr_impostor.cpp)         # LR-359: the free camera, impostor frames
    target_sources(lr_sim_tests PRIVATE tests/test_lr_under3d.cpp)          # LR-311
    target_sources(lr_sim_tests PRIVATE tests/test_lr_craft3d.cpp)          # LR-279
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_taste.cpp)        # LR-273
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_impressions.cpp)  # LR-313
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_playtest_fixes.cpp)  # LR-316/317/318/321
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_mixture.cpp)      # LR-282
    target_sources(lr_sim_tests PRIVATE tests/test_lr_sim_part_recipe.cpp)  # LR-281
    target_include_directories(lr_sim_tests PRIVATE src tests)
    target_link_libraries(lr_sim_tests PRIVATE lr_sim lr_client2d lr_view asr_warnings)
    target_sources(lr_sim_tests PRIVATE tests/test_lr_view_proto.cpp)   # LR-363: the view protocol for the UE client
    target_compile_definitions(lr_sim_tests PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    # The suite is split by test name: the long multi-year worlds (cmake/test_labels.cmake)
    # run as lr_sim_slow, label "full"; the rest is lr_sim, label "fast".
    include(cmake/test_labels.cmake)
    lr_add_sim_tests(lr_sim_tests)
    add_executable(lr_combat_tests tests/main.cpp tests/test_lr_combat.cpp)
    target_include_directories(lr_combat_tests PRIVATE src tests)
    target_link_libraries(lr_combat_tests PRIVATE lr_combat asr_warnings)
    target_compile_definitions(lr_combat_tests PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME lr_combat COMMAND lr_combat_tests)
    # LR-378: the landscape generator's mechanics on its own fixture (tests/data/landscape)
    add_executable(lr_landscape_tests tests/main.cpp tests/test_lr_landscape.cpp)
    target_include_directories(lr_landscape_tests PRIVATE src tests)
    target_link_libraries(lr_landscape_tests PRIVATE lr_landscape lr_landscape_core asr_warnings)
    target_compile_definitions(lr_landscape_tests PRIVATE LR_SIM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME lr_landscape COMMAND lr_landscape_tests)
    # C++ core vs the Python prototype's tables (n=3000, seed 1), +-5 pp per cell
    add_test(NAME lr_combat_golden COMMAND lr_combat_tables --n 3000 --seed 1
            --golden ${CMAKE_SOURCE_DIR}/tests/data/combat/golden_combat_sim_n3000_seed1.md --tol 5)
    # LR-236: the sim step's budget (gdd/PLAYABLE_ROADMAP.md E4): two days of the test world, a tick's own work
    # p99/max and any substep in ms (the first day has the region's genesis, ~230 ms once). Wide limits: they
    # catch the spikes of seconds (LR-208), not a few ms of noise between machines.
    add_test(NAME lr_sim_budget COMMAND lr_sim_runner --days 2 --seed 7 --budget-p99 50 --budget-max 100 --budget-sub-max 500)
    set_tests_properties(lr_sim_budget PROPERTIES TIMEOUT 120)
    # LR-330: the roleplay scenarios (content/scenarios): the player's moves as commands, the world's
    # answers as checks; a known failure carries its Jira task and is expected (an unexpected pass fails too)
    add_test(NAME lr_scenarios COMMAND lr_sim_runner --scenario ${CMAKE_SOURCE_DIR}/content/scenarios)
    set_tests_properties(lr_scenarios PROPERTIES TIMEOUT 300)
    # LR-369: the ASCII client's panels fit and line up in columns (tools/game_2d/web/ascii_panels.js)
    find_program(LR_NODE node)
    if(LR_NODE)
        add_test(NAME lr_ascii_panels COMMAND ${LR_NODE} ${CMAKE_SOURCE_DIR}/tests/ascii_panels_test.js ${CMAKE_SOURCE_DIR})
        set_tests_properties(lr_ascii_panels PROPERTIES LABELS fast TIMEOUT 60)
    endif()
    # LR-340: the talk runner with its canned model (no network, no key)
    if(NOT WIN32)
        add_test(NAME lr_llm_talk_dry COMMAND lr_llm_talk --dry --scenario free,deal,apprentice,group --out ${CMAKE_BINARY_DIR}/llm_talk_dry)
        set_tests_properties(lr_llm_talk_dry PROPERTIES TIMEOUT 300)
    endif()
    # LR-203: the rooms' floors plain and seamless, the campfire and the drying rack with their own pictures
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import numpy; import PIL"
                RESULT_VARIABLE LR_FLOORS_TEST_DEPS OUTPUT_QUIET ERROR_QUIET)
        if(LR_FLOORS_TEST_DEPS EQUAL 0)
            add_test(NAME lr_floors COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/content_gen/vibe_art/floors_check.py")
            set_tests_properties(lr_floors PROPERTIES TIMEOUT 30)
        endif()
    endif()
    if(LR_SIM_ONLY)
        lr_label_tests()
        return()
    endif()
    if(TARGET asr_engine_gui)
        # The interface layer on a software renderer: the face, typing, sliders.
        add_executable(asr_ui_tests tests/main.cpp tests/test_ui.cpp)
        target_link_libraries(asr_ui_tests PRIVATE asr_engine_gui asr_warnings)
        add_test(NAME ui COMMAND asr_ui_tests)
        set_tests_properties(ui PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
    if(TARGET asr_engine_viewport)
        add_executable(asr_engine_viewport_tests tests/main.cpp tests/test_dag_viewport_gpu.cpp)
        target_link_libraries(asr_engine_viewport_tests PRIVATE asr_engine_viewport asr_engine_gui asr_warnings)
        if(ASR_TEST_GPU)
            add_test(NAME engine_viewport_gpu COMMAND asr_engine_viewport_tests)
            set_tests_properties(engine_viewport_gpu PROPERTIES LABELS "gpu" TIMEOUT 60
                    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        endif()
    endif()
    add_executable(asr_engine_module_tests tests/main.cpp tests/test_engine_modules.cpp
            tests/test_recursive_impostor.cpp tests/test_impostor_hierarchy.cpp
            tests/test_camera.cpp tests/test_camera_matrix.cpp
            tests/test_plate_field.cpp tests/test_range_field.cpp tests/test_erosion_field.cpp
            tests/test_world_store.cpp tests/test_world_source.cpp tests/test_biomes.cpp)
    target_link_libraries(asr_engine_module_tests PRIVATE asr_representation asr_terrain_generator
            asr_virtual_geometry asr_impostors asr_world_store asr_world_source asr_biomes asr_warnings)
    add_test(NAME engine_modules COMMAND asr_engine_module_tests)
    add_executable(asr_animation_tests tests/main.cpp tests/test_animation.cpp)
    target_link_libraries(asr_animation_tests PRIVATE asr_animation asr_warnings)
    add_test(NAME animation COMMAND asr_animation_tests)
    set_tests_properties(animation PROPERTIES TIMEOUT 20)
    set_tests_properties(engine_modules PROPERTIES TIMEOUT 45)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME external_profiler COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_SOURCE_DIR}/tests/test_external_profiler.py")
        set_tests_properties(external_profiler PROPERTIES TIMEOUT 30)
        execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import numpy; import PIL"
                RESULT_VARIABLE ASR_DEPTH_TEST_DEPS OUTPUT_QUIET ERROR_QUIET)
        if(ASR_DEPTH_TEST_DEPS EQUAL 0)
            add_test(NAME impostor_depth_baker COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_SOURCE_DIR}/tests/test_impostor_depth.py")
            set_tests_properties(impostor_depth_baker PROPERTIES TIMEOUT 30)
        endif()
    endif()
    if(ASR_BUILD_CLIENT AND ASR_PREPARE_SCENE_MODELS)
        add_test(NAME ue_asset_import COMMAND "${ASR_SCENE_PYTHON}"
                "${CMAKE_SOURCE_DIR}/tests/test_prepare_ue_assets.py")
        set_tests_properties(ue_asset_import PROPERTIES TIMEOUT 60)
    endif()
    add_executable(asr_smart_mesh_tests tests/main.cpp tests/test_smart_mesh.cpp)
    target_link_libraries(asr_smart_mesh_tests PRIVATE asr_geometry asr_warnings)
    if(ASR_BUILD_CLIENT)
        target_compile_definitions(asr_smart_mesh_tests PRIVATE ASR_SMART_RENDER_TESTS=1)
        target_link_libraries(asr_smart_mesh_tests PRIVATE asr_engine_render)
    endif()
    target_sources(asr_smart_mesh_tests PRIVATE tests/test_cluster_dag.cpp
            tests/test_instance_hierarchy.cpp tests/test_page_residency.cpp)
    target_sources(asr_smart_mesh_tests PRIVATE
            src/engine/render/systems/instance_hierarchy_select.cpp)
    target_sources(asr_smart_mesh_tests PRIVATE tests/test_quad_mass.cpp)
    target_sources(asr_smart_mesh_tests PRIVATE tests/test_region_mass.cpp)
    add_test(NAME smart_mesh_components COMMAND asr_smart_mesh_tests)
    set_tests_properties(smart_mesh_components PROPERTIES TIMEOUT 30)
    add_executable(asr_world_system_tests tests/main.cpp tests/test_world_system.cpp
            tests/test_scene_entities.cpp tests/test_terrain_brush.cpp tests/test_world_delta.cpp
            tests/test_ground_edits.cpp tests/test_world_tools.cpp)
    target_link_libraries(asr_world_system_tests PRIVATE asr_world asr_warnings)
    add_test(NAME world_system COMMAND asr_world_system_tests)
    set_tests_properties(world_system PROPERTIES TIMEOUT 30)
    add_executable(asr_scene_view_tests tests/main.cpp tests/test_scene_view.cpp
            tests/test_camera_matrix.cpp tests/test_scene_scatter.cpp tests/test_ecology_shadow.cpp)
    target_link_libraries(asr_scene_view_tests PRIVATE asr_world asr_camera asr_warnings)
    add_test(NAME scene_view COMMAND asr_scene_view_tests)
    set_tests_properties(scene_view PROPERTIES TIMEOUT 30)
    if(ASR_BUILD_CLIENT)
        # The old world view's menus without a window (the Campfire client and its
        # Explorer are gone; these read only the menus and the instance arena).
        add_executable(asr_ring_tests
                tests/main.cpp
                tests/test_instance_arena.cpp
                tests/test_environment_menu.cpp
                tests/test_draw_distance.cpp
                tests/test_water_bodies.cpp
                src/game/client/world_dials.cpp)
        target_link_libraries(asr_ring_tests PRIVATE asr_world asr_game_render asr_engine_gui
                nlohmann_json SDL3::SDL3-static SDL3_image::SDL3_image-static asr_warnings)
        lr_copy_shader_runtime(asr_ring_tests)
        add_test(NAME ring_stream COMMAND asr_ring_tests)

        # Explicit GPU readback check, not a dependency of headless CI runs.
        add_executable(asr_height_page_gpu_tests
                tests/main.cpp
                tests/test_cluster_cull_gpu.cpp
                tests/test_indirect_draw_gpu.cpp
                tests/test_height_page_atlas_gpu.cpp
                tests/test_slope_shadow_gpu.cpp tests/test_impostor_cache_gpu.cpp)
        if(ASR_ENABLE_DIAGNOSTICS)
            target_sources(asr_height_page_gpu_tests PRIVATE tests/test_grass_cull_gpu.cpp)
        endif()
        target_link_libraries(asr_height_page_gpu_tests PRIVATE asr_game_render asr_warnings)
        if(ASR_TEST_GPU)
            add_test(NAME height_page_gpu COMMAND asr_height_page_gpu_tests)
            set_tests_properties(height_page_gpu PROPERTIES LABELS "gpu" TIMEOUT 60)
        endif()
    endif()
    add_executable(asr_tests
            tests/main.cpp
            tests/test_camera.cpp
            tests/test_camera_matrix.cpp
            tests/test_fixed.cpp
            tests/test_worldgen.cpp
            tests/test_hybrid_terrain.cpp
            tests/test_world_mesh.cpp
            tests/test_environment.cpp
            tests/test_water_queries.cpp
            tests/test_natural_basins.cpp
            tests/test_soil.cpp
            tests/test_world_spatial.cpp
            tests/test_world_nav.cpp
            tests/test_terrain_streaming.cpp
            tests/test_terrain_adaptive.cpp
            tests/test_terrain_refinement.cpp
            tests/test_terrain_plan.cpp
            tests/test_terrain_lod.cpp
            tests/test_terrain_height_pages.cpp
            tests/test_tile_mesh.cpp
            tests/test_engine_clock.cpp)
    target_link_libraries(asr_tests PRIVATE asr_generation asr_world asr_camera nlohmann_json asr_warnings)
    target_sources(asr_tests PRIVATE tests/test_terrain_config.cpp)
    target_sources(asr_tests PRIVATE tests/test_world_layout.cpp tests/test_world_layers.cpp tests/test_world_compose.cpp
            tests/test_world_stages.cpp tests/test_world_import.cpp tests/test_world_procedural.cpp)
    target_link_libraries(asr_tests PRIVATE asr_world_source)
    target_sources(asr_tests PRIVATE tests/test_scene_scatter.cpp)
    target_sources(asr_tests PRIVATE tests/test_world_scale.cpp tests/test_land_coverage.cpp
            tests/test_terrain_source.cpp)
    add_test(NAME unit COMMAND asr_tests)

    # The procedural environment's mechanism alone: engine code, a synthetic
    # world, no game - small enough to build and run on its own.
    add_executable(asr_environment_tests tests/main.cpp tests/test_procedural_environment.cpp)
    target_include_directories(asr_environment_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
    target_link_libraries(asr_environment_tests PRIVATE asr_environment asr_warnings)
    add_test(NAME environment COMMAND asr_environment_tests)

    add_executable(asr_terrain_tests
            tests/main.cpp
            tests/test_hybrid_terrain.cpp
            tests/test_terrain_adaptive.cpp
            tests/test_terrain_refinement.cpp
            tests/test_terrain_plan.cpp
            tests/test_terrain_lod.cpp
            tests/test_terrain_height_pages.cpp
            tests/test_terrain_cut.cpp
            tests/test_water_selection.cpp
            tests/test_tile_mesh.cpp)
    target_link_libraries(asr_terrain_tests PRIVATE asr_world nlohmann_json asr_warnings)
    target_sources(asr_terrain_tests PRIVATE tests/test_terrain_config.cpp)
    target_sources(asr_terrain_tests PRIVATE tests/test_scene_scatter.cpp)
    target_sources(asr_terrain_tests PRIVATE tests/test_terrain_source_tree.cpp)
    target_sources(asr_terrain_tests PRIVATE tests/test_plate_field.cpp)
    target_sources(asr_terrain_tests PRIVATE tests/test_range_field.cpp)
    target_sources(asr_terrain_tests PRIVATE tests/test_erosion_field.cpp)
    target_sources(asr_terrain_tests PRIVATE tests/test_terrain_foundation.cpp)
    target_sources(asr_terrain_tests PRIVATE tests/test_natural_basins.cpp)
    target_sources(asr_terrain_tests PRIVATE tests/test_world_scale.cpp tests/test_land_coverage.cpp
            tests/test_terrain_source.cpp)
    add_test(NAME terrain_unit COMMAND asr_terrain_tests)
    set_tests_properties(terrain_unit PROPERTIES TIMEOUT 120)

    # CPU render systems, on their own so they stay fast and windowless.
    add_executable(asr_render_system_tests
            tests/main.cpp
            tests/test_instance_gather.cpp
            tests/test_level_select.cpp
            tests/test_frustum_cull.cpp
            tests/test_horizon_cull.cpp
            tests/test_terrain_gather.cpp
            tests/test_cluster_draws.cpp
            tests/test_source_cluster_draws.cpp)
    target_link_libraries(asr_render_system_tests PRIVATE asr_render_systems asr_warnings)
    add_test(NAME render_systems COMMAND asr_render_system_tests)
endif()

# Every test gets a ctest label: "fast" (the sim's quick checks, the default
# layer) or "full" (everything else). See cmake/test_labels.cmake.
if(ASR_BUILD_TESTS)
    lr_label_tests()
endif()
