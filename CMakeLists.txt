cmake_minimum_required(VERSION 3.25)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
	message(FATAL_ERROR
		"In-source builds are not allowed. Use: cmake --preset debug"
	)
endif()

project(mana VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MANA_TESTS "Build tests." OFF)
option(MANA_WARNINGS_AS_ERRORS "Treat warnings as errors." OFF)

include(cmake/mana-zaban.cmake)

file(GLOB_RECURSE mana_sources CONFIGURE_DEPENDS lib/*.cpp)

add_library(mana-static STATIC ${mana_sources})
add_library(mana::static ALIAS mana-static)
set_target_properties(mana-static PROPERTIES
	OUTPUT_NAME mana
	POSITION_INDEPENDENT_CODE ON
)
target_compile_features(mana-static PUBLIC cxx_std_26)
target_include_directories(mana-static PUBLIC
	${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(mana-static PUBLIC zaban::static zirsakht::static)

if(MSVC)
	set(mana_warnings /W4 $<$<BOOL:${MANA_WARNINGS_AS_ERRORS}>:/WX>)
else()
	set(mana_warnings -Wall -Wextra -Wpedantic
		$<$<BOOL:${MANA_WARNINGS_AS_ERRORS}>:-Werror>)
endif()
target_compile_options(mana-static PRIVATE ${mana_warnings})

if(MANA_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
