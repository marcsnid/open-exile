# Packs a scenario directory into a .boes archive.
# Usage:
#   cmake -DINPUT_DIR=<dir> -DOUTPUT_FILE=<file> -DSTAGE_DIR=<dir> -P PackScenario.cmake

if(NOT INPUT_DIR OR NOT OUTPUT_FILE OR NOT STAGE_DIR)
	message(FATAL_ERROR "PackScenario.cmake requires INPUT_DIR, OUTPUT_FILE, and STAGE_DIR")
endif()

file(REMOVE_RECURSE "${STAGE_DIR}")
file(MAKE_DIRECTORY "${STAGE_DIR}/scenario")
file(COPY "${INPUT_DIR}/" DESTINATION "${STAGE_DIR}/scenario")

get_filename_component(output_dir "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${output_dir}")

execute_process(
	COMMAND "${CMAKE_COMMAND}" -E chdir "${STAGE_DIR}"
		"${CMAKE_COMMAND}" -E tar cfz "${OUTPUT_FILE}" scenario
	RESULT_VARIABLE result)
if(NOT result EQUAL 0)
	message(FATAL_ERROR "Failed to create ${OUTPUT_FILE}")
endif()
