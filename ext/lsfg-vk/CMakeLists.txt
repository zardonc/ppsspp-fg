file(GLOB_RECURSE LSFG_SOURCES CONFIGURE_DEPENDS
	lsfg-vk-backend/src/*.cpp
	lsfg-vk-common/src/*.cpp)
add_library(lsfg_backend STATIC ${LSFG_SOURCES} ../../Common/Crypto/sha256.cpp)
target_compile_features(lsfg_backend PRIVATE cxx_std_20)
target_include_directories(lsfg_backend PUBLIC
	lsfg-vk-backend/include lsfg-vk-backend/src lsfg-vk-common/include)
target_compile_options(lsfg_backend PRIVATE -fexceptions -frtti)
target_link_libraries(lsfg_backend PUBLIC dl)
if(PPSSPP_LSFG_GAME)
	target_sources(lsfg_backend PRIVATE ../../android/jni/lsfg_game.cpp ../../android/jni/lsfg_game_bridge.cpp)
	target_include_directories(lsfg_backend PRIVATE ../..)
	target_link_libraries(lsfg_backend PUBLIC log)
	target_link_libraries(Common lsfg_backend)
endif()

add_library(lsfg_probe SHARED ../../android/jni/lsfg_probe.cpp)
target_compile_features(lsfg_probe PRIVATE cxx_std_20)
target_compile_options(lsfg_probe PRIVATE -fexceptions -frtti)
target_link_libraries(lsfg_probe PRIVATE lsfg_backend vulkan log)
target_link_options(lsfg_probe PRIVATE "-Wl,-z,max-page-size=16384")
