# Qt 客户端与服务端分别链接现有业务库。密文格式、网络协议和浏览器宿主沿用原实现。
cmake_minimum_required(VERSION 3.24)
project(PBsyncQt LANGUAGES C CXX RC)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Qml Quick QuickControls2 Concurrent Network)
set(win "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(repo "${win}/../..")
set(store "${repo}/Sources/UnifiedVault")
set(reader "${repo}/Sources/BookmarkReader")
add_compile_definitions(UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 QT_NO_KEYWORDS)
file(MAKE_DIRECTORY "${PACKAGE_DIR}")
configure_file(qt.conf "${PACKAGE_DIR}/qt.conf" COPYONLY)
include_directories("${win}/src" "${win}/webdav" "${store}")
add_library(platform STATIC "${win}/src/vault.cpp")
target_link_libraries(platform PUBLIC bcrypt crypt32 ole32)
add_library(vault_core STATIC "${store}/sql_vault.cpp" "${store}/vault_wire.cpp" "${store}/remote_vault.cpp"
    "${win}/src/dav.cpp" "${win}/src/browser_bridge.cpp" "${win}/src/browser_setup.cpp"
    "${win}/src/browser_credentials.cpp" "${win}/src/windows_hello.cpp" "${win}/src/bookmark_web.cpp")
file(GLOB gumbo CONFIGURE_DEPENDS "${reader}/gumbo/*.c")
target_sources(vault_core PRIVATE ${gumbo} "${reader}/archive_html.cpp" "${reader}/archive_markdown.cpp" "${reader}/reader.cpp")
target_include_directories(vault_core PRIVATE "${reader}/include" "${reader}/gumbo" "${SQL_INCLUDE}")
target_compile_definitions(vault_core PRIVATE SQLITE_HAS_CODEC)
target_link_libraries(vault_core PUBLIC platform "${SQL_OBJECT}" "${CRYPTO_LIBRARY}" z bcrypt crypt32 runtimeobject winhttp ws2_32 shlwapi xmllite shell32)
target_link_libraries(vault_core PUBLIC comctl32 gdiplus dwmapi uxtheme)
add_library(dav_core STATIC "${win}/webdav/server.cpp" "${win}/webdav/requests.cpp"
    "${win}/webdav/shared_directories.cpp" "${win}/webdav/fixture.cpp")
target_link_libraries(dav_core PUBLIC platform httpapi iphlpapi ws2_32)
foreach(app IN ITEMS PBsync PBsync-WebDAV)
    qt_add_executable(${app} WIN32 native_host.cpp ui_tools.cpp ui.qrc "${RESOURCE_DIR}/${app}.rc")
    target_link_libraries(${app} PRIVATE Qt6::Widgets Qt6::Quick Qt6::QuickControls2 Qt6::Qml Qt6::Concurrent
        wtsapi32 comdlg32 shell32 dwmapi comctl32 gdiplus winhttp)
    set_target_properties(${app} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PACKAGE_DIR}")
endforeach()
target_sources(PBsync PRIVATE site_icons.cpp client_main.cpp session.cpp recovery_view.cpp credential_prompt.cpp library.cpp integrations.cpp)
target_include_directories(PBsync PRIVATE "${reader}/gumbo")
target_link_libraries(PBsync PRIVATE vault_core Qt6::Network)
target_sources(PBsync-WebDAV PRIVATE service_main.cpp service.cpp)
target_link_libraries(PBsync-WebDAV PRIVATE dav_core)

# 图形契约验收使用真实界面和临时加密库；测试程序单独构建，不随发布目录分发。
if(PBSYNC_QT_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test Network)
    qt_add_executable(QtWindowsCheck site_icons.cpp ../tests/qt_windows_check.cpp ../tests/qt_dialog_checks.cpp session.cpp recovery_view.cpp credential_prompt.cpp integrations.cpp library.cpp
        service.cpp ui_tools.cpp ui.qrc)
    target_include_directories(QtWindowsCheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${reader}/gumbo")
    target_link_libraries(QtWindowsCheck PRIVATE Qt6::Test Qt6::Widgets Qt6::Quick Qt6::QuickControls2 Qt6::Network
        Qt6::Concurrent vault_core dav_core comdlg32)
    add_custom_command(TARGET QtWindowsCheck POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:Qt6::Test>" "$<TARGET_FILE_DIR:QtWindowsCheck>")
endif()
