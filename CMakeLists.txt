cmake_minimum_required(VERSION 3.24)

project(OpenBoE
	VERSION 0.2.0
	DESCRIPTION "Open Blades of Exile"
	LANGUAGES CXX)

# ---------------------------------------------------------------------------
# Global build configuration
# ---------------------------------------------------------------------------

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

if(CMAKE_SIZEOF_VOID_P EQUAL 4)
	message(FATAL_ERROR "Open Blades of Exile is 64-bit only.")
endif()

option(OBOE_BUILD_GAME "Build the game" ON)
option(OBOE_BUILD_PCED "Build the character editor" ON)
option(OBOE_BUILD_SCENED "Build the scenario editor" ON)
option(OBOE_BUILD_TESTS "Build the unit tests" ON)

include(GNUInstallDirs)

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------

find_package(SDL3 CONFIG REQUIRED)
find_package(SDL3_image CONFIG REQUIRED)
find_package(SDL3_ttf CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

if(APPLE)
	enable_language(OBJCXX)
	set(CMAKE_OBJCXX_STANDARD 23)
	set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
	find_library(COCOA_FRAMEWORK Cocoa REQUIRED)
	find_library(APPKIT_FRAMEWORK AppKit REQUIRED)
endif()

# Vendored dependencies.
add_library(oboe_fmt STATIC
	deps/fmtlib/src/format.cc
	deps/fmtlib/src/os.cc)
target_include_directories(oboe_fmt PUBLIC deps/fmtlib/include)

add_library(pugixml STATIC deps/pugixml/pugixml.cpp)
target_include_directories(pugixml PUBLIC deps/pugixml)

# Dear ImGui: immediate-mode UI toolkit used for the modern dialog/window
# layer. Vendored at the release tag; only the core and the SDL3 backends the
# game needs are compiled.
add_library(oboe_imgui STATIC
	deps/imgui/imgui.cpp
	deps/imgui/imgui_draw.cpp
	deps/imgui/imgui_tables.cpp
	deps/imgui/imgui_widgets.cpp
	deps/imgui/backends/imgui_impl_sdl3.cpp
	deps/imgui/backends/imgui_impl_sdlrenderer3.cpp)
target_include_directories(oboe_imgui PUBLIC deps/imgui deps/imgui/backends)
target_link_libraries(oboe_imgui PUBLIC SDL3::SDL3)

# nlohmann/json: single-header JSON library, used for game profiles and config
add_library(json INTERFACE)
target_include_directories(json INTERFACE deps/json/single_include)

# ---------------------------------------------------------------------------
# Source layout
# ---------------------------------------------------------------------------

set(OBOE_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src")

set(OBOE_INCLUDE_DIRS
	${OBOE_SRC}
	${OBOE_SRC}/gfx/compat
	${OBOE_SRC}/dialogxml
	${OBOE_SRC}/dialogxml/dialogs
	${OBOE_SRC}/dialogxml/widgets
	${OBOE_SRC}/fileio
	${OBOE_SRC}/fileio/gzstream
	${OBOE_SRC}/fileio/resmgr
	${OBOE_SRC}/gfx
	${OBOE_SRC}/scenario
	${OBOE_SRC}/tools
	${OBOE_SRC}/universe
)

file(GLOB OBOE_TOOLS_SOURCES CONFIGURE_DEPENDS
	${OBOE_SRC}/tools/*.cpp
	${OBOE_SRC}/*.cpp
	${OBOE_SRC}/gamedef/*.cpp
	${OBOE_SRC}/endless/*.cpp
	${OBOE_SRC}/fileio/*.cpp
	${OBOE_SRC}/fileio/gzstream/*.cpp
	${OBOE_SRC}/fileio/resmgr/*.cpp
	${OBOE_SRC}/client/*.cpp
	${OBOE_SRC}/gfx/*.cpp
	${OBOE_SRC}/scenario/*.cpp
	${OBOE_SRC}/universe/*.cpp)
# Platform-specific files are added explicitly below.
list(FILTER OBOE_TOOLS_SOURCES EXCLUDE REGEX "\\.(win|linux|mac)\\.cpp$")

file(GLOB OBOE_DIALOG_SOURCES CONFIGURE_DEPENDS
	${OBOE_SRC}/dialogxml/*.cpp
	${OBOE_SRC}/dialogxml/dialogs/*.cpp
	${OBOE_SRC}/dialogxml/modern/*.cpp
	${OBOE_SRC}/dialogxml/widgets/*.cpp)

if(APPLE)
	file(GLOB OBOE_PLATFORM_SOURCES CONFIGURE_DEPENDS
		${OBOE_SRC}/tools/*.mac.mm
		${OBOE_SRC}/fileio/*.mac.mm)
	list(APPEND OBOE_PLATFORM_SOURCES ${OBOE_SRC}/gfx/qdpict.mac.cpp)
elseif(WIN32)
	file(GLOB OBOE_PLATFORM_SOURCES CONFIGURE_DEPENDS
		${OBOE_SRC}/tools/*.win.cpp
		${OBOE_SRC}/fileio/*.win.cpp)
else()
	file(GLOB OBOE_PLATFORM_SOURCES CONFIGURE_DEPENDS
		${OBOE_SRC}/tools/*.linux.cpp)
endif()

# ---------------------------------------------------------------------------
# Common library
# ---------------------------------------------------------------------------

add_library(oboe_common STATIC
	${OBOE_TOOLS_SOURCES}
	${OBOE_DIALOG_SOURCES}
	${OBOE_PLATFORM_SOURCES}
	${OBOE_SRC}/sfx.cpp
	${OBOE_SRC}/gfx/compat/ui.cpp
	${OBOE_SRC}/gfx/backend/backend.cpp
	${OBOE_SRC}/gfx/backend/sdl3/sdl3_window.cpp
	${OBOE_SRC}/gfx/backend/compat/compat_renderer.cpp)

target_include_directories(oboe_common PUBLIC
	${OBOE_INCLUDE_DIRS}
	deps/Catch2/include/external
	deps/cppcodec)

target_compile_definitions(oboe_common PUBLIC $<$<CONFIG:Debug>:DEBUG=1>)

target_link_libraries(oboe_common PUBLIC
	oboe_fmt
	pugixml
	oboe_imgui
	json
	SDL3::SDL3
	SDL3_image::SDL3_image
	SDL3_ttf::SDL3_ttf
	ZLIB::ZLIB
	Threads::Threads)

if(APPLE)
	target_compile_options(oboe_common PUBLIC -include global.hpp)
	target_link_libraries(oboe_common PUBLIC ${COCOA_FRAMEWORK} ${APPKIT_FRAMEWORK} objc)
elseif(WIN32)
	target_include_directories(oboe_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/rsrc/menus)
	if(MSVC)
		target_compile_options(oboe_common PUBLIC /FIglobal.hpp)
	else()
		target_compile_options(oboe_common PUBLIC -include global.hpp)
	endif()
else()
	target_compile_options(oboe_common PUBLIC -include global.hpp -fpermissive)
	find_package(X11 REQUIRED)
	target_link_libraries(oboe_common PUBLIC X11::X11)
endif()

# ---------------------------------------------------------------------------
# Applications
# ---------------------------------------------------------------------------

set(OBOE_RUNTIME_DIR "${CMAKE_BINARY_DIR}/bin")

function(oboe_add_app target output_name)
	cmake_parse_arguments(OBOE_APP "" "PLIST;ICON" "" ${ARGN})
	add_executable(${target} ${OBOE_APP_UNPARSED_ARGUMENTS})
	target_link_libraries(${target} PRIVATE oboe_common)
	set_target_properties(${target} PROPERTIES
		OUTPUT_NAME "${output_name}"
		RUNTIME_OUTPUT_DIRECTORY "${OBOE_RUNTIME_DIR}")
	if(APPLE AND OBOE_APP_PLIST)
		# Package as a proper macOS .app bundle so the Dock, app menu and
		# command-tab behave like a real application.
		set(app_dir "${OBOE_RUNTIME_DIR}/${output_name}.app")
		set(bundle_commands
			COMMAND ${CMAKE_COMMAND} -E rm -rf "${app_dir}"
			COMMAND ${CMAKE_COMMAND} -E make_directory "${app_dir}/Contents/MacOS"
			COMMAND ${CMAKE_COMMAND} -E make_directory "${app_dir}/Contents/Resources"
			COMMAND ${CMAKE_COMMAND} -E copy "${OBOE_APP_PLIST}" "${app_dir}/Contents/Info.plist")
		if(OBOE_APP_ICON)
			list(APPEND bundle_commands
				COMMAND ${CMAKE_COMMAND} -E copy "${OBOE_APP_ICON}" "${app_dir}/Contents/Resources/")
		endif()
		list(APPEND bundle_commands
			COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:${target}>" "${app_dir}/Contents/MacOS/")
		add_custom_command(TARGET ${target} POST_BUILD ${bundle_commands} VERBATIM)
	endif()
endfunction()

if(OBOE_BUILD_GAME)
	set(OBOE_GAME_SOURCES
		${OBOE_SRC}/game/boe.actions.cpp
		${OBOE_SRC}/game/boe.combat.cpp
		${OBOE_SRC}/game/boe.dlgutil.cpp
		${OBOE_SRC}/game/boe.fileio.cpp
		${OBOE_SRC}/game/boe.graphics.cpp
		${OBOE_SRC}/game/boe.graphutil.cpp
		${OBOE_SRC}/game/boe.infodlg.cpp
		${OBOE_SRC}/game/boe.items.cpp
		${OBOE_SRC}/game/boe.locutils.cpp
		${OBOE_SRC}/game/boe.main.cpp
		${OBOE_SRC}/game/boe.monster.cpp
		${OBOE_SRC}/game/boe.newgraph.cpp
		${OBOE_SRC}/game/boe.party.cpp
		${OBOE_SRC}/game/boe.specials.cpp
		${OBOE_SRC}/game/boe.startup.cpp
		${OBOE_SRC}/game/boe.text.cpp
		${OBOE_SRC}/game/boe.town.cpp
		${OBOE_SRC}/game/boe.townspec.cpp
		${OBOE_SRC}/game/boe.ui.cpp
		${OBOE_SRC}/game/hud/layout.cpp
		${OBOE_SRC}/game/hud/mapview.cpp
		${OBOE_SRC}/game/hud/hud_manager.cpp
		${OBOE_SRC}/pcedit/pc.editors.cpp
		${OBOE_SRC}/fileio/fileio_party.cpp
		${OBOE_SRC}/view_dialogs.cpp)
	if(APPLE)
		list(APPEND OBOE_GAME_SOURCES
			${OBOE_SRC}/game/boe.appleevents.mm
			${OBOE_SRC}/game/boe.menus.mac.mm)
	elseif(WIN32)
		list(APPEND OBOE_GAME_SOURCES ${OBOE_SRC}/game/boe.menus.win.cpp)
	else()
		list(APPEND OBOE_GAME_SOURCES
			${OBOE_SRC}/game/boe.menus.linux.cpp
			${OBOE_SRC}/game/boe.menu.cpp)
	endif()
	oboe_add_app(boe_game "Blades of Exile" PLIST "${CMAKE_CURRENT_SOURCE_DIR}/pkg/mac/BoE-Info.plist" ICON "${CMAKE_CURRENT_SOURCE_DIR}/rsrc/mac/BoE.icns" ${OBOE_GAME_SOURCES})
endif()

if(OBOE_BUILD_PCED)
	set(OBOE_PCED_SOURCES
		${OBOE_SRC}/pcedit/pc.action.cpp
		${OBOE_SRC}/pcedit/pc.editors.cpp
		${OBOE_SRC}/pcedit/pc.fileio.cpp
		${OBOE_SRC}/pcedit/pc.graphics.cpp
		${OBOE_SRC}/pcedit/pc.main.cpp
		${OBOE_SRC}/fileio/fileio_party.cpp)
	if(APPLE)
		list(APPEND OBOE_PCED_SOURCES
			${OBOE_SRC}/pcedit/pc.appleevents.mm
			${OBOE_SRC}/pcedit/pc.menus.mac.mm)
	elseif(WIN32)
		list(APPEND OBOE_PCED_SOURCES ${OBOE_SRC}/pcedit/pc.menus.win.cpp)
	else()
		list(APPEND OBOE_PCED_SOURCES
			${OBOE_SRC}/pcedit/pc.menus.linux.cpp
			${OBOE_SRC}/pcedit/pc.menu.cpp)
	endif()
	oboe_add_app(boe_pcedit "BoE Character Editor" PLIST "${CMAKE_CURRENT_SOURCE_DIR}/pkg/mac/BoECharEd-Info.plist" ${OBOE_PCED_SOURCES})
endif()

if(OBOE_BUILD_SCENED)
	set(OBOE_SCENED_SOURCES
		${OBOE_SRC}/scenedit/scen.actions.cpp
		${OBOE_SRC}/scenedit/scen.btnmg.cpp
		${OBOE_SRC}/scenedit/scen.core.cpp
		${OBOE_SRC}/scenedit/scen.fileio.cpp
		${OBOE_SRC}/scenedit/scen.graphics.cpp
		${OBOE_SRC}/scenedit/scen.keydlgs.cpp
		${OBOE_SRC}/scenedit/scen.locpicker.cpp
		${OBOE_SRC}/scenedit/scen.main.cpp
		${OBOE_SRC}/scenedit/scen.sdfpicker.cpp
		${OBOE_SRC}/scenedit/scen.townout.cpp
		${OBOE_SRC}/scenedit/scen.undo.cpp
		${OBOE_SRC}/view_dialogs.cpp
		${OBOE_SRC}/fileio/fileio_party.cpp
		${OBOE_SRC}/damage.cpp)
	if(APPLE)
		list(APPEND OBOE_SCENED_SOURCES
			${OBOE_SRC}/scenedit/scen.appleevents.mm
			${OBOE_SRC}/scenedit/scen.menus.mac.mm)
	elseif(WIN32)
		list(APPEND OBOE_SCENED_SOURCES ${OBOE_SRC}/scenedit/scen.menus.win.cpp)
	else()
		list(APPEND OBOE_SCENED_SOURCES
			${OBOE_SRC}/scenedit/scen.menus.linux.cpp
			${OBOE_SRC}/scenedit/scen.menu.cpp)
	endif()
	oboe_add_app(boe_scenedit "BoE Scenario Editor" PLIST "${CMAKE_CURRENT_SOURCE_DIR}/pkg/mac/BoEScenEd-Info.plist" ${OBOE_SCENED_SOURCES})
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------

if(OBOE_BUILD_TESTS)
	enable_testing()
	file(GLOB OBOE_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/test/*.cpp)
	add_executable(boe_test
		${OBOE_TEST_SOURCES}
		${OBOE_SRC}/game/hud/layout.cpp
		${OBOE_SRC}/game/hud/mapview.cpp
		${OBOE_SRC}/game/hud/hud_manager.cpp
		${OBOE_SRC}/scenedit/scen.fileio.cpp)
	target_include_directories(boe_test PRIVATE deps/Catch2/single_include/catch2)
	target_link_libraries(boe_test PRIVATE oboe_common)
	set_target_properties(boe_test PROPERTIES
		RUNTIME_OUTPUT_DIRECTORY "${OBOE_RUNTIME_DIR}")

	set(OBOE_TEST_DATA "${CMAKE_BINARY_DIR}/test")
	add_custom_command(TARGET boe_test POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory "${OBOE_TEST_DATA}"
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CMAKE_CURRENT_SOURCE_DIR}/test/files" "${OBOE_TEST_DATA}/files"
		COMMAND ${CMAKE_COMMAND} -E make_directory "${OBOE_TEST_DATA}/junk"
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/strings" "${CMAKE_BINARY_DIR}/rsrc/strings"
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/dialogs" "${CMAKE_BINARY_DIR}/rsrc/dialogs"
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/fonts" "${CMAKE_BINARY_DIR}/rsrc/fonts"
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/graphics" "${CMAKE_BINARY_DIR}/rsrc/graphics"
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/cursors" "${CMAKE_BINARY_DIR}/rsrc/cursors"
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/games" "${CMAKE_BINARY_DIR}/rsrc/games"
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/sounds" "${CMAKE_BINARY_DIR}/rsrc/sounds")
	add_test(NAME boe_tests COMMAND boe_test WORKING_DIRECTORY "${OBOE_TEST_DATA}")
endif()

# ---------------------------------------------------------------------------
# Runtime data staging
# ---------------------------------------------------------------------------

set(OBOE_DATA_DIR "${OBOE_RUNTIME_DIR}/data")
add_custom_target(oboe_stage_data ALL
	COMMAND ${CMAKE_COMMAND} -E make_directory "${OBOE_DATA_DIR}"
	COMMAND ${CMAKE_COMMAND} -E make_directory "${OBOE_DATA_DIR}/shaders"
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/cursors" "${OBOE_DATA_DIR}/cursors"
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/dialogs" "${OBOE_DATA_DIR}/dialogs"
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/fonts" "${OBOE_DATA_DIR}/fonts"
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/graphics" "${OBOE_DATA_DIR}/graphics"
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/games" "${OBOE_DATA_DIR}/games"
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/sounds" "${OBOE_DATA_DIR}/sounds"
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/strings" "${OBOE_DATA_DIR}/strings"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
		"${CMAKE_CURRENT_SOURCE_DIR}/src/gfx/mask.frag" "${OBOE_DATA_DIR}/shaders/mask.frag"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
		"${CMAKE_CURRENT_SOURCE_DIR}/src/gfx/mask.vert" "${OBOE_DATA_DIR}/shaders/mask.vert"
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_CURRENT_SOURCE_DIR}/doc" "${OBOE_RUNTIME_DIR}/docs")

# ---------------------------------------------------------------------------
# Scenario and base packaging
# ---------------------------------------------------------------------------

set(OBOE_SCENARIO_DIR "${OBOE_RUNTIME_DIR}/Blades of Exile Scenarios")
set(OBOE_BASE_DIR "${OBOE_RUNTIME_DIR}/Blades of Exile Base")
set(OBOE_SCENARIO_STAGE "${CMAKE_BINARY_DIR}/scenario-stage")

function(oboe_pack_archive name input_dir output_dir)
	set(output "${output_dir}/${name}.boes")
	file(GLOB_RECURSE inputs CONFIGURE_DEPENDS "${input_dir}/*")
	add_custom_command(
		OUTPUT "${output}"
		COMMAND ${CMAKE_COMMAND}
			-DINPUT_DIR=${input_dir}
			-DOUTPUT_FILE=${output}
			-DSTAGE_DIR=${OBOE_SCENARIO_STAGE}/${name}
			-P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/PackScenario.cmake
		DEPENDS ${inputs}
			"${CMAKE_CURRENT_SOURCE_DIR}/cmake/PackScenario.cmake"
		VERBATIM)
endfunction()

set(OBOE_PACKED_ARCHIVES)
foreach(scenario IN ITEMS busywork valleydy stealth zakhazi)
	oboe_pack_archive(${scenario}
		"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/scenarios/${scenario}"
		"${OBOE_SCENARIO_DIR}")
	list(APPEND OBOE_PACKED_ARCHIVES "${OBOE_SCENARIO_DIR}/${scenario}.boes")
endforeach()
foreach(base IN ITEMS bladbase cavebase)
	oboe_pack_archive(${base}
		"${CMAKE_CURRENT_SOURCE_DIR}/rsrc/bases/${base}"
		"${OBOE_BASE_DIR}")
	list(APPEND OBOE_PACKED_ARCHIVES "${OBOE_BASE_DIR}/${base}.boes")
endforeach()

add_custom_target(oboe_stage_scenarios ALL DEPENDS ${OBOE_PACKED_ARCHIVES})

# ---------------------------------------------------------------------------
# SDL3 backend smoke test
# ---------------------------------------------------------------------------

add_executable(boe_sdl3_smoke
	${OBOE_SRC}/gfx/backend/sdl3/smoke.cpp
	${OBOE_SRC}/gfx/backend/sdl3/sdl3_window.cpp)
target_include_directories(boe_sdl3_smoke PRIVATE ${OBOE_SRC})
target_link_libraries(boe_sdl3_smoke PRIVATE SDL3::SDL3 SDL3_image::SDL3_image SDL3_ttf::SDL3_ttf)
set_target_properties(boe_sdl3_smoke PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${OBOE_RUNTIME_DIR}")

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------

if(OBOE_BUILD_GAME)
	install(TARGETS boe_game RUNTIME DESTINATION .)
endif()
if(OBOE_BUILD_PCED)
	install(TARGETS boe_pcedit RUNTIME DESTINATION .)
endif()
if(OBOE_BUILD_SCENED)
	install(TARGETS boe_scenedit RUNTIME DESTINATION .)
endif()
if(OBOE_BUILD_TESTS)
	install(TARGETS boe_test RUNTIME DESTINATION .)
endif()
install(TARGETS boe_sdl3_smoke RUNTIME DESTINATION .)
install(DIRECTORY "${OBOE_RUNTIME_DIR}/docs" DESTINATION .)
install(DIRECTORY "${OBOE_DATA_DIR}" DESTINATION .)
install(DIRECTORY "${OBOE_SCENARIO_DIR}" DESTINATION .)
install(DIRECTORY "${OBOE_BASE_DIR}" DESTINATION .)
