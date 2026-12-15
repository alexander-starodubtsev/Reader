# ci/ios.toolchain.cmake
# Базовая настройка под iOS (arm64, минимальная версия — при необходимости)
set(CMAKE_SYSTEM_NAME iOS)
set(CMAKE_OSX_ARCHITECTURES arm64)
set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0" CACHE STRING "")

# Если рядом лежит conan_toolchain.cmake для iOS-профиля — подключаем его.
# Conan с профилем os=iOS уже выставит нужные флаги и sysroot.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../build/generators/conan_toolchain.cmake")
  include("${CMAKE_CURRENT_LIST_DIR}/../build/generators/conan_toolchain.cmake")
endif()

# Компиляторный кэш для собственного кода
set(CMAKE_C_COMPILER_LAUNCHER   ccache CACHE STRING "" FORCE)
set(CMAKE_CXX_COMPILER_LAUNCHER ccache CACHE STRING "" FORCE)
