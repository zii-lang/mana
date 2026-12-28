find_package(GTest QUIET)
if(NOT GTest_FOUND)
	message(STATUS "GoogleTest not found; fetching GoogleTest with FetchContent.")
	include(FetchContent)
	FetchContent_Declare(
		googletest
		GIT_REPOSITORY
		https://github.com/google/googletest.git
		GIT_TAG
		v1.18.0
		GIT_SHALLOW
		TRUE
	)
	set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
	FetchContent_MakeAvailable(googletest)
endif()

# Every .cpp file below this directory is a test.
file(GLOB_RECURSE mana_test_sources CONFIGURE_DEPENDS *.cpp)

add_executable(mana_tests ${mana_test_sources})
target_include_directories(mana_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(mana_tests PRIVATE ${mana_warnings})
target_link_libraries(mana_tests PRIVATE
	mana::static GTest::gtest GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(mana_tests)
