cmake_minimum_required(VERSION 3.10)
project(PCBCaseTool CXX C)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenGL REQUIRED)
find_package(GLEW REQUIRED)
find_package(glfw3 3.3 REQUIRED)
find_package(ZLIB REQUIRED)

# 核心层：网格与几何、格式 IO、模型管理，均不依赖图形库
set(CORE_SOURCES
    mesh.cpp
    mesh_io.cpp
    ply_off_io.cpp
    gltf_io.cpp
    texture_io.cpp
    ext_common.cpp
    fbx_io.cpp
    dae_io.cpp
    step_io.cpp
    usdz_io.cpp
    vdb_io.cpp
    case_builder.cpp
    connectors.cpp
    model_manager.cpp
    slicer.cpp
)

add_executable(pcb_case
    main.cpp
    hud.cpp
    file_dialog.cpp
    ui_panel.cpp
    font_io.cpp
    third_party/tinyfiledialogs/tinyfiledialogs.c
    ${CORE_SOURCES}
)
target_include_directories(pcb_case PRIVATE ${OPENGL_INCLUDE_DIRS})
target_link_libraries(pcb_case PRIVATE glfw GLEW::GLEW ${OPENGL_LIBRARIES} ZLIB::ZLIB)

# ImGui 可选：vendored 官方 v1.90.9 源码，默认开启；关闭时 ini + 快捷键方案照常工作
option(PCB_ENABLE_IMGUI "Enable vendored ImGui parameter panel" ON)
if(PCB_ENABLE_IMGUI)
    set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
    set(IMGUI_SOURCES
        ${IMGUI_DIR}/imgui.cpp
        ${IMGUI_DIR}/imgui_draw.cpp
        ${IMGUI_DIR}/imgui_tables.cpp
        ${IMGUI_DIR}/imgui_widgets.cpp
        ${IMGUI_DIR}/backends/imgui_impl_glfw.cpp
        ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
    )
    target_sources(pcb_case PRIVATE ${IMGUI_SOURCES})
    target_include_directories(pcb_case PRIVATE ${IMGUI_DIR} ${IMGUI_DIR}/backends)
    target_compile_definitions(pcb_case PRIVATE PCB_ENABLE_IMGUI=1)
    if(MSVC)
    else()
        # 第三方源码不跟随项目 -Wall -Wextra
        set_source_files_properties(${IMGUI_SOURCES} PROPERTIES COMPILE_FLAGS "-w")
    endif()
endif()

# 无头回归自检：不链接任何图形库，可在无 OpenGL 环境下运行
add_executable(selftest
    selftest.cpp
    ${CORE_SOURCES}
)

target_link_libraries(selftest PRIVATE ZLIB::ZLIB)

# 跨平台：HUD 用 stb_truetype 文字光栅化、文件对话框用 tinyfiledialogs，
# 不再依赖 Windows GDI / comdlg32。tinyfiledialogs 各平台需要少量系统库。
if(WIN32)
    target_link_libraries(pcb_case PRIVATE ole32)
elseif(APPLE)
    target_link_libraries(pcb_case PRIVATE ${CMAKE_DL_LIBS})
else()
    target_link_libraries(pcb_case PRIVATE ${CMAKE_DL_LIBS})
    find_package(Threads REQUIRED)
    target_link_libraries(pcb_case PRIVATE Threads::Threads)
endif()

if(MSVC)
    target_compile_options(pcb_case PRIVATE /W3)
    target_compile_options(selftest PRIVATE /W3)
else()
    target_compile_options(pcb_case PRIVATE -Wall -Wextra)
    target_compile_options(selftest PRIVATE -Wall -Wextra)
    # 第三方 vendored 源码（stb_image / stb_truetype / tinyfiledialogs）不跟随项目告警等级
    set_source_files_properties(texture_io.cpp font_io.cpp
        third_party/tinyfiledialogs/tinyfiledialogs.c
        PROPERTIES COMPILE_FLAGS "-w")
endif()
