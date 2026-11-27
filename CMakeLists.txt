cmake_minimum_required(VERSION 3.10)
project(PCBCaseTool CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenGL REQUIRED)
find_package(GLEW REQUIRED)
find_package(glfw3 3.3 REQUIRED)

set(CORE_SOURCES mesh.cpp case_builder.cpp)

add_executable(pcb_case
    main.cpp
    hud.cpp
    file_dialog.cpp
    ${CORE_SOURCES}
)
target_include_directories(pcb_case PRIVATE ${OPENGL_INCLUDE_DIRS})
target_link_libraries(pcb_case PRIVATE glfw GLEW::GLEW ${OPENGL_LIBRARIES})

# 无头回归自检：不链接任何图形库，可在无 OpenGL 环境下运行
add_executable(selftest
    selftest.cpp
    ${CORE_SOURCES}
)

if(WIN32)
    # HUD 用 GDI 生成文字纹理；文件对话框用公共对话框
    target_link_libraries(pcb_case PRIVATE gdi32 comdlg32)
endif()

if(MSVC)
    target_compile_options(pcb_case PRIVATE /W3)
    target_compile_options(selftest PRIVATE /W3)
else()
    target_compile_options(pcb_case PRIVATE -Wall -Wextra)
    target_compile_options(selftest PRIVATE -Wall -Wextra)
endif()
