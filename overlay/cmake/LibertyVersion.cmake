# Single source of truth for Liberty City VR version metadata.
# Reads overlay/VERSION (copied to the root of assembled trees as VERSION).

function(libertyvr_load_version)
	set(_version_file "")
	if(DEFINED LIBERTYVR_OVERLAY_DIR AND EXISTS "${LIBERTYVR_OVERLAY_DIR}/VERSION")
		set(_version_file "${LIBERTYVR_OVERLAY_DIR}/VERSION")
	elseif(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../VERSION")
		get_filename_component(_version_file "${CMAKE_CURRENT_LIST_DIR}/../VERSION" ABSOLUTE)
	else()
		message(FATAL_ERROR "Missing Liberty City VR VERSION file.")
	endif()

	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_version_file}")
	file(STRINGS "${_version_file}" _version_lines ENCODING UTF-8)

	set(_ver_name "")
	set(_ver_code "")
	set(_ver_stage "")
	foreach(_line IN LISTS _version_lines)
		string(STRIP "${_line}" _trimmed)
		if(_trimmed STREQUAL "" OR _trimmed MATCHES "^#")
			continue()
		endif()
		if(_trimmed MATCHES "^VERSION_NAME=(.+)$")
			set(_ver_name "${CMAKE_MATCH_1}")
		elseif(_trimmed MATCHES "^VERSION_CODE=([0-9]+)$")
			set(_ver_code "${CMAKE_MATCH_1}")
		elseif(_trimmed MATCHES "^RELEASE_STAGE=(.+)$")
			set(_ver_stage "${CMAKE_MATCH_1}")
		endif()
	endforeach()

	if(NOT _ver_name MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+")
		message(FATAL_ERROR "Invalid or missing VERSION_NAME in ${_version_file}: '${_ver_name}'")
	endif()
	if(NOT _ver_code MATCHES "^[0-9]+$")
		message(FATAL_ERROR "Invalid or missing VERSION_CODE in ${_version_file}: '${_ver_code}'")
	endif()
	if(_ver_stage STREQUAL "")
		set(_ver_stage "RELEASE")
	endif()

	string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)" _ver_numeric "${_ver_name}")
	set(_ver_major "${CMAKE_MATCH_1}")
	set(_ver_minor "${CMAKE_MATCH_2}")
	set(_ver_patch "${CMAKE_MATCH_3}")
	set(LIBERTYVR_VERSION_NAME "${_ver_name}" PARENT_SCOPE)
	set(LIBERTYVR_VERSION_NUMERIC "${_ver_numeric}" PARENT_SCOPE)
	set(LIBERTYVR_VERSION_MAJOR "${_ver_major}" PARENT_SCOPE)
	set(LIBERTYVR_VERSION_MINOR "${_ver_minor}" PARENT_SCOPE)
	set(LIBERTYVR_VERSION_PATCH "${_ver_patch}" PARENT_SCOPE)
	set(LIBERTYVR_VERSION_CODE "${_ver_code}" PARENT_SCOPE)
	set(LIBERTYVR_RELEASE_STAGE "${_ver_stage}" PARENT_SCOPE)
endfunction()

function(libertyvr_apply_version_definitions TARGET_NAME)
	target_compile_definitions(${TARGET_NAME} PRIVATE
		"LIBERTYVR_VERSION_TEXT=\"${LIBERTYVR_VERSION_NAME}\""
		"LIBERTYVR_VERSION_MAJOR=${LIBERTYVR_VERSION_MAJOR}"
		"LIBERTYVR_VERSION_MINOR=${LIBERTYVR_VERSION_MINOR}"
		"LIBERTYVR_VERSION_PATCH=${LIBERTYVR_VERSION_PATCH}"
		"LIBERTYVR_VERSION_CODE=${LIBERTYVR_VERSION_CODE}"
		"LIBERTYVR_RELEASE_STAGE=\"${LIBERTYVR_RELEASE_STAGE}\"")
endfunction()
