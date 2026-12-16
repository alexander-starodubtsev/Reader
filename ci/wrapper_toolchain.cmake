# ci/wrapper_toolchain.cmake
# Подключаем тулчейн Conan (компилятор, флаги, пути к зависимостям)
include(${CMAKE_CURRENT_LIST_DIR}/../@CONAN_TOOLCHAIN@)

# Переопределяем лаунчеры ТОЛЬКО для сборки приложения.
# Сборка зависимостей Conan уже завершена на предыдущем шаге,
# поэтому этот wrapper не влияет на кэширование FFmpeg/Qt.
if(NOT "@COMPILER_CACHE@" STREQUAL "")
  set(CMAKE_C_COMPILER_LAUNCHER   "@COMPILER_CACHE@" CACHE STRING "" FORCE)
  set(CMAKE_CXX_COMPILER_LAUNCHER "@COMPILER_CACHE@" CACHE STRING "" FORCE)
endif()
