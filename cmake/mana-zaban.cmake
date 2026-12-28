include(FetchContent)

message(STATUS "Fetching zaban library.")

set(ZABAN_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZABAN_BUILD_STATIC ON CACHE BOOL "" FORCE)

# Zaban brings Zirsakht with it.
FetchContent_Declare(
	zaban
	GIT_REPOSITORY
	https://github.com/zii-lang/zaban.git
	GIT_TAG
	main
)

FetchContent_MakeAvailable(zaban)
