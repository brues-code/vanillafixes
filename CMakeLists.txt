cmake_minimum_required(VERSION 3.16...3.26)

# Set the default build type to "Release"
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	message(STATUS "Setting build type to 'Release' as none was specified.")
	set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Choose the type of build." FORCE)

	# Set the possible values of build type for cmake-gui
	set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
else()
	message(STATUS "Build type is set to '${CMAKE_BUILD_TYPE}'.")
endif()

# Set 32-bit platform for Visual Studio generator
if(CMAKE_GENERATOR MATCHES "Visual Studio")
	set(CMAKE_GENERATOR_PLATFORM Win32)
endif()

# A release build gets the version of its git tag from CI
set(VF_VERSION "0.0.0" CACHE STRING "Version (MAJOR.MINOR.PATCH)")
project(vanillafixes VERSION ${VF_VERSION} LANGUAGES C)

# Check for 32-bit environment
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
	message(
		FATAL_ERROR
		"A 32-bit environment is required to compile VanillaFixes. Launch CMake with the x86 VS Native Tools command prompt."
	)
endif()

add_compile_definitions(
	"VF_VERSION=\"${PROJECT_VERSION}\""
	VF_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
	VF_VERSION_MINOR=${PROJECT_VERSION_MINOR}
	VF_VERSION_PATCH=${PROJECT_VERSION_PATCH})

option(BUILD_DLL "Build the DLL (VfPatcher.dll)" ON)
option(BUILD_LAUNCHER "Build the launcher (VanillaFixes.exe)" ON)
option(BUILD_TESTS "Build the tests (MSVC only)" OFF)

if(BUILD_DLL)
	add_subdirectory(src/dll)
endif()

if(BUILD_LAUNCHER)
	add_subdirectory(src/launcher)
endif()

if(BUILD_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
