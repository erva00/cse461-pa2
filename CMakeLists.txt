cmake_minimum_required(VERSION 3.10)
project(pa2 C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(OpenGL_GL_PREFERENCE GLVND)
find_package(OpenGL REQUIRED)
find_package(glfw3 REQUIRED)

add_executable(pa2
  src/main.cpp
  src/scene.cpp
  src/stb_impl.cpp
  external/glad/src/gl.c
)

target_include_directories(pa2 PRIVATE src external/glad/include)
target_link_libraries(pa2 glfw OpenGL::GL tinyxml2 ${CMAKE_DL_LIBS})

# The program reads the shader files from this folder at run time,
# so after a shader change we only need to restart the program, not rebuild.
target_compile_definitions(pa2 PRIVATE SHADER_DIR="${CMAKE_SOURCE_DIR}/shaders/")
