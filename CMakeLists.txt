cmake_minimum_required(VERSION 3.21)
project(CodexQuotaOverlay VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/utf-8)
endif()
set(qt_components Core Widgets Network)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(Qt6 6.5 QUIET COMPONENTS ${qt_components})
else()
  find_package(Qt6 6.5 REQUIRED COMPONENTS ${qt_components})
endif()

set(overlay_core_sources
  src/quota.cpp
  src/services/codexappserver.cpp
  src/services/codexappserver.h
  src/services/resetforecastservice.cpp
  src/services/resetforecastservice.h
  src/viewmodels/quotaviewmodel.cpp
  src/viewmodels/quotaviewmodel.h
)
set(overlay_sources
  src/main.cpp
  ${overlay_core_sources}
  src/views/overlay.cpp
  src/views/overlay.ui
  src/views/resetradardialog.ui
  src/views/quotarow.cpp
  src/views/quotarow.ui
)
if(Qt6_FOUND)
  set(qt_package Qt6)
  qt_standard_project_setup()
  qt_add_executable(CodexQuotaOverlay WIN32 ${overlay_sources})
else()
  find_package(Qt5 5.15 REQUIRED COMPONENTS ${qt_components})
  set(qt_package Qt5)
  include(GNUInstallDirs)
  add_executable(CodexQuotaOverlay ${overlay_sources})
  set_target_properties(CodexQuotaOverlay PROPERTIES
    AUTOMOC ON
    AUTOUIC ON
    INSTALL_RPATH_USE_LINK_PATH ON
  )
endif()

target_include_directories(CodexQuotaOverlay PRIVATE src)
target_link_libraries(CodexQuotaOverlay PRIVATE ${qt_package}::Widgets ${qt_package}::Network)
install(TARGETS CodexQuotaOverlay RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(Qt6_FOUND)
  qt_generate_deploy_app_script(TARGET CodexQuotaOverlay OUTPUT_SCRIPT deploy NO_TRANSLATIONS)
  install(SCRIPT ${deploy})
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(quota_test tests/quota_test.cpp src/quota.cpp)
  target_include_directories(quota_test PRIVATE src)
  target_link_libraries(quota_test PRIVATE ${qt_package}::Core)
  add_test(NAME quota_protocol COMMAND quota_test)

  add_executable(refresh_test tests/refresh_test.cpp ${overlay_core_sources})
  set_target_properties(refresh_test PROPERTIES AUTOMOC ON)
  target_include_directories(refresh_test PRIVATE src)
  target_link_libraries(refresh_test PRIVATE ${qt_package}::Gui ${qt_package}::Network)
  add_test(NAME quota_account_switch COMMAND refresh_test account-switch)
  add_test(NAME quota_refresh_notifications COMMAND refresh_test quota-notifications)
  add_test(NAME quota_refresh_diagnostics COMMAND refresh_test refresh-diagnostics)
  add_test(NAME public_reset_forecast COMMAND refresh_test reset-forecast)
  set_tests_properties(quota_account_switch quota_refresh_notifications quota_refresh_diagnostics public_reset_forecast
    PROPERTIES TIMEOUT 20)
endif()
