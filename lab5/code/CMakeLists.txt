cmake_minimum_required(VERSION 3.20)
project(ActivityTicketing LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 统计测试覆盖率（gcov）：cmake -DENABLE_COVERAGE=ON ...
option(ENABLE_COVERAGE "用 --coverage 编译，统计测试覆盖率" OFF)
if(ENABLE_COVERAGE)
  add_compile_options(--coverage -O0 -g)
  add_link_options(--coverage)
endif()

# Windows 上静态链接运行库，exe 拷到其他电脑也能直接运行。
function(link_static target)
  if(WIN32)
    target_link_options(${target} PRIVATE -static)
  endif()
endfunction()

# 业务核心：领域模型、数据层和 12 个业务模块，不依赖界面，
# Windows 和 Linux 都能编译。
add_library(ticketing_core STATIC
  src/common/file_util.cc
  src/common/json.cc
  src/common/text_util.cc
  src/common/time_util.cc
  src/domain/model.cc
  src/data/store.cc
  src/service/account_service.cc
  src/service/activity_service.cc
  src/service/audit_log.cc
  src/service/checkin_service.cc
  src/service/comment_service.cc
  src/service/favorite_service.cc
  src/service/notifier.cc
  src/service/query_service.cc
  src/service/registration_service.cc
  src/service/review_service.cc
  src/service/scheduler.cc
  src/service/stats_service.cc
  src/service/system.cc
)
target_include_directories(ticketing_core PUBLIC src)
target_compile_options(ticketing_core PRIVATE -Wall -Wextra)

# 网络：TCP 封装、报文格式和客户端同步。
find_package(Threads REQUIRED)
add_library(ticketing_net STATIC
  src/net/socket.cc
  src/net/protocol.cc
  src/net/connection.cc
)
target_compile_options(ticketing_net PRIVATE -Wall -Wextra)
target_link_libraries(ticketing_net PUBLIC ticketing_core Threads::Threads)
if(WIN32)
  target_link_libraries(ticketing_net PUBLIC ws2_32)
endif()

# 服务器（控制台程序）：保存公共数据，按北京时间运行定时调度。
add_library(ticketing_server_lib STATIC src/server/data_server.cc)
target_compile_options(ticketing_server_lib PRIVATE -Wall -Wextra)
target_link_libraries(ticketing_server_lib PUBLIC ticketing_net)

add_executable(ticketing_server src/server/server_main.cc)
target_compile_options(ticketing_server PRIVATE -Wall -Wextra)
target_link_libraries(ticketing_server PRIVATE ticketing_server_lib)
link_static(ticketing_server)

# HTTP 接口服务（实验五）：与桌面客户端共用业务核心。
# Docker 镜像用 Dockerfile 中的 g++ 命令直接编译，不依赖 CMake。
add_library(ticketing_api_lib STATIC
  src/http/http_server.cc
  src/http/message.cc
  src/http/request_parser.cc
  src/api/api_service.cc
  src/api/session_table.cc
)
target_compile_options(ticketing_api_lib PRIVATE -Wall -Wextra)
target_link_libraries(ticketing_api_lib PUBLIC ticketing_net)

add_executable(ticketing_api src/api/api_main.cc)
target_compile_options(ticketing_api PRIVATE -Wall -Wextra)
target_link_libraries(ticketing_api PRIVATE ticketing_api_lib)
link_static(ticketing_api)

# 桌面客户端：Dear ImGui（Win32 + DirectX 11 后端），只能在 Windows 上构建。
if(WIN32)
  set(IMGUI_DIR third_party/imgui)
  add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
  )
  target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)

  add_executable(ticketing_app WIN32
    src/main.cc
    src/ui/app.cc
    src/ui/screens_public.cc
    src/ui/screens_personal.cc
    src/ui/screens_manage.cc
    src/ui/theme.cc
    src/ui/date_picker.cc
    src/ui/texture.cc
  )
  target_include_directories(ticketing_app PRIVATE src)
  # 第三方头文件按系统头文件处理，不显示其中的编译警告。
  target_include_directories(ticketing_app SYSTEM PRIVATE third_party)
  target_compile_options(ticketing_app PRIVATE -Wall -Wextra)
  target_link_libraries(ticketing_app PRIVATE ticketing_net imgui
    d3d11 d3dcompiler dxgi dwmapi gdi32 imm32)
  link_static(ticketing_app)

  # 程序运行时需要的图片资源，复制到 exe 旁边。
  add_custom_command(TARGET ticketing_app POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      ${CMAKE_SOURCE_DIR}/assets/mascot.png
      $<TARGET_FILE_DIR:ticketing_app>/mascot.png)
endif()

# 测试。
enable_testing()

# 业务规则测试（不依赖测试框架）。
add_executable(ticketing_tests tests/core_test.cc)
target_link_libraries(ticketing_tests PRIVATE ticketing_server_lib)
target_compile_options(ticketing_tests PRIVATE -Wall -Wextra)
link_static(ticketing_tests)
add_test(NAME core_test COMMAND ticketing_tests)

# GTest 单元测试与集成测试（实验四）。没有安装 GTest 时跳过。
find_package(GTest QUIET)
if(GTest_FOUND)
  add_executable(unit_tests tests/unit_time_test.cc)
  target_link_libraries(unit_tests PRIVATE ticketing_core GTest::gtest_main)
  add_test(NAME unit_tests COMMAND unit_tests)

  add_executable(integration_tests tests/integration_test.cc)
  target_link_libraries(integration_tests PRIVATE ticketing_server_lib
    GTest::gtest_main)
  add_test(NAME integration_tests COMMAND integration_tests)

  # 实验四修复的缺陷对应的回归测试。
  add_executable(regression_tests tests/regression_test.cc)
  target_link_libraries(regression_tests PRIVATE ticketing_core
    GTest::gtest_main)
  add_test(NAME regression_tests COMMAND regression_tests)

  # 实验五：HTTP 报文与 JSON 解析，以及公共接口。
  add_executable(http_tests tests/http_test.cc)
  target_link_libraries(http_tests PRIVATE ticketing_api_lib
    GTest::gtest_main)
  add_test(NAME http_tests COMMAND http_tests)

  add_executable(api_tests tests/api_test.cc)
  target_link_libraries(api_tests PRIVATE ticketing_api_lib
    GTest::gtest_main)
  add_test(NAME api_tests COMMAND api_tests)
else()
  message(STATUS "未找到 GTest，只编译 core_test")
endif()
