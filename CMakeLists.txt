cmake_minimum_required(VERSION 3.21)
project(CodexQuotaOverlay VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/utf-8)
endif()
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Widgets Network)
qt_add_executable(CodexQuotaOverlay WIN32
  src/main.cpp
  src/quota.cpp
  src/services/codexappserver.cpp
  src/services/codexappserver.h
  src/viewmodels/quotaviewmodel.cpp
  src/viewmodels/quotaviewmodel.h
  src/views/overlay.cpp
  src/views/overlay.ui
  src/views/quotarow.cpp
  src/views/quotarow.ui
)
set_target_properties(CodexQuotaOverlay PROPERTIES AUTOMOC ON AUTOUIC ON)
target_include_directories(CodexQuotaOverlay PRIVATE src)
target_link_libraries(CodexQuotaOverlay PRIVATE Qt6::Widgets Qt6::Network)
install(TARGETS CodexQuotaOverlay RUNTIME DESTINATION bin)
qt_generate_deploy_app_script(TARGET CodexQuotaOverlay OUTPUT_SCRIPT deploy NO_TRANSLATIONS)
install(SCRIPT ${deploy})
include(CTest)
if(BUILD_TESTING)
  add_executable(quota_test tests/quota_test.cpp src/quota.cpp)
  target_include_directories(quota_test PRIVATE src)
  target_link_libraries(quota_test PRIVATE Qt6::Core)
  add_test(NAME quota_protocol COMMAND quota_test)
endif()
