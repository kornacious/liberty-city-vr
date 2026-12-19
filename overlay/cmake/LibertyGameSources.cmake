# Shared re3/VR source selection; platform services are selected by the caller.
	set(GAME_DIRS
		animation audio buildings collision control core entities extras
		fakerw math modelinfo objects peds renderer rw save skel skel/android
		text vehicles weapons)

	set(GAME_SOURCES "")
	foreach(d ${GAME_DIRS})
		file(GLOB _dir_sources CONFIGURE_DEPENDS "${RE3_ROOT}/src/${d}/*.cpp")
		list(APPEND GAME_SOURCES ${_dir_sources})
	endforeach()
	# Conditional translation units excluded from player builds unless opted in.
	set(VEHICLE_CAPTURE_SOURCE "${RE3_ROOT}/src/vehicles/VehicleCapture.cpp")
	list(REMOVE_ITEM GAME_SOURCES "${VEHICLE_CAPTURE_SOURCE}")
	if(LIBERTYVR_VEHICLE_CAPTURE)
		list(APPEND GAME_SOURCES "${VEHICLE_CAPTURE_SOURCE}")
	endif()
	set(VR_CULL_VIZ_SOURCE "${RE3_ROOT}/src/renderer/VrCullViz.cpp")
	list(REMOVE_ITEM GAME_SOURCES "${VR_CULL_VIZ_SOURCE}")
	if(LIBERTYVR_DEV_TOOLS)
		list(APPEND GAME_SOURCES "${VR_CULL_VIZ_SOURCE}")
	endif()

	# Quest audio uses a native AAudio SFX mixer and the Android platform
	# decoder for long radio/cutscene streams.  The desktop OpenAL/Miles
	# backends carry host-only libraries and are deliberately not linked.
	list(REMOVE_ITEM GAME_SOURCES
		"${RE3_ROOT}/src/audio/sampman_oal.cpp"
		"${RE3_ROOT}/src/audio/sampman_miles.cpp"
		"${RE3_ROOT}/src/audio/sampman_null.cpp"
		"${RE3_ROOT}/src/extras/GitSHA1.cpp")

	# GitSHA1.cpp is generated, not committed; the desktop build makes it with
	# printHash.bat as a prebuild step.
	execute_process(
		COMMAND git rev-parse HEAD
		WORKING_DIRECTORY "${RE3_ROOT}"
		OUTPUT_VARIABLE GIT_SHA1
		OUTPUT_STRIP_TRAILING_WHITESPACE
		ERROR_QUIET)
	if(NOT GIT_SHA1)
		set(GIT_SHA1 "unknown")
	endif()
	configure_file("${RE3_ROOT}/src/extras/GitSHA1.cpp.in"
	               "${CMAKE_CURRENT_BINARY_DIR}/GitSHA1.cpp" @ONLY)
	list(APPEND GAME_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/GitSHA1.cpp")
	# Native Quest hands share the authored UltimateXR mesh loader with the
	# desktop VR build. QuestWeaponVR is the Android input/interaction adapter;
	# it deliberately does not own another OpenXR session or stereo renderer.
	list(APPEND GAME_SOURCES
		"${RE3_ROOT}/src/vr/VRHandModel.cpp"
		"${RE3_ROOT}/src/vr/QuestDrivingVR.cpp"
		"${RE3_ROOT}/src/vr/QuestDrivingCalibration.cpp"
		"${RE3_ROOT}/src/vr/QuestRadio.cpp"
		"${RE3_ROOT}/src/audio/QuestPortableAudio.cpp"
		"${RE3_ROOT}/src/vr/QuestPda.cpp"
		"${RE3_ROOT}/src/vr/QuestPdaApps.cpp"
		"${RE3_ROOT}/src/vr/QuestPdaRender.cpp"
		"${RE3_ROOT}/src/vr/QuestSpeedometer.cpp"
		"${RE3_ROOT}/src/vr/QuestWeaponVR.cpp"
		"${RE3_ROOT}/src/vr/QuestWeaponCalibration.cpp"
		"${RE3_ROOT}/src/vr/VrWeaponVisuals.cpp"
		"${RE3_ROOT}/src/vr/VrDrivingVisuals.cpp"
		"${RE3_ROOT}/src/vr/VrDrivingTrainCamera.cpp"
		"${RE3_ROOT}/src/vr/VrWorldInteractionRuntime.cpp"
		"${RE3_ROOT}/src/net/NetGameSession.cpp")

	list(APPEND LIBERTYVR_SOURCES ${GAME_SOURCES})

	foreach(d ${GAME_DIRS} "")
		list(APPEND GAME_INCLUDES "${RE3_ROOT}/src/${d}")
	endforeach()
	list(APPEND GAME_INCLUDES "${RE3_ROOT}/src" "${RE3_ROOT}/src/audio/oal"
	                         "${RE3_ROOT}/src/vr" "${RE3_ROOT}/src/net")
	# The skeleton reaches into the app layer for the storage roots.
	list(APPEND GAME_INCLUDES "${LIBERTYVR_APP_DIR}")
