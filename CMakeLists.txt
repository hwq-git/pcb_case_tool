cmake_minimum_required(VERSION 3.10)
project(PCBCaseTool CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenGL REQUIRED)
find_package(GLEW REQUIRED)
find_package(glfw3 3.3 REQUIRED)

add_executable(pcb_case
    main.cpp
    mesh.cpp
    case_builder.cpp
)

target_include_directories(pcb_case PRIVATE ${OPENGL_INCLUDE_DIRS})
target_link_libraries(pcb_case PRIVATE glfw GLEW::GLEW ${OPENGL_LIBRARIES})

if(MSVC)
    target_compile_options(pcb_case PRIVATE /W3)
else()
    target_compile_options(pcb_case PRIVATE -Wall -Wextra)
endif()
