if(NOT MSVC)
	message(FATAL_ERROR "The tests need MSVC: the fake game is written in its inline assembly.")
endif()

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
include_directories("${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/dll")
link_libraries(shlwapi winmm user32)

# Has the startup code of the game that VfPatcher.dll looks for
add_executable(fakegame WIN32 "fakegame.c")
add_library(testmod SHARED "testmod.c")
add_library(fakedxvk SHARED "fakedxvk.c")

# VfPatcher.dll on a processor whose timestamp counter is not usable
add_library(unstable_patcher SHARED
	"unstable_tsc.c"
	"${CMAKE_SOURCE_DIR}/src/dll/dll.c"
	"${CMAKE_SOURCE_DIR}/src/dll/dxvk.c"
	"${CMAKE_SOURCE_DIR}/src/dll/game.c"
	"${CMAKE_SOURCE_DIR}/src/loader.c"
	"${CMAKE_SOURCE_DIR}/src/os.c")

add_executable(vf_tests "tests.c" "${CMAKE_SOURCE_DIR}/src/loader.c")

# The names in tests.c. They do not depend on each other and can run at the same time (ctest -j).
foreach(test lists calibration launch mods dxvk unstable_counter)
	add_test(NAME ${test} COMMAND vf_tests ${test}
		"$<TARGET_FILE:vanillafixes_launcher>"
		"$<TARGET_FILE:vanillafixes_dll>"
		"$<TARGET_FILE:unstable_patcher>"
		"$<TARGET_FILE:fakegame>"
		"$<TARGET_FILE:testmod>"
		"$<TARGET_FILE:fakedxvk>")
	set_tests_properties(${test} PROPERTIES TIMEOUT 60)
endforeach()
