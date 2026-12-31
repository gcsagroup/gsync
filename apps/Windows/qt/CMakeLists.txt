# Qt 客户端与服务端分别链接现有业务库。密文格式、网络协议和浏览器宿主沿用原实现。
cmake_minimum_required(VERSION 3.24)
project(GsyncQt LANGUAGES C CXX RC)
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
    "${win}/src/browser_credentials.cpp" "${win}/src/windows_hello.cpp" "${win}/src/passport_key.cpp" "${win}/src/bookmark_web.cpp")
file(GLOB gumbo CONFIGURE_DEPENDS "${reader}/gumbo/*.c")
target_sources(vault_core PRIVATE ${gumbo} "${reader}/archive_html.cpp" "${reader}/archive_markdown.cpp" "${reader}/reader.cpp" "${reader}/ai_reader.cpp")
target_include_directories(vault_core PRIVATE "${reader}/include" "${reader}/gumbo" "${SQL_INCLUDE}")
target_compile_definitions(vault_core PRIVATE SQLITE_HAS_CODEC)
target_link_libraries(vault_core PUBLIC platform "${SQL_OBJECT}" "${CRYPTO_LIBRARY}" z bcrypt crypt32 runtimeobject winhttp ws2_32 shlwapi xmllite shell32)
target_link_libraries(vault_core PUBLIC comctl32 gdiplus dwmapi uxtheme ncrypt)
add_library(dav_core STATIC "${win}/webdav/server.cpp" "${win}/webdav/requests.cpp"
    "${win}/webdav/shared_directories.cpp" "${win}/webdav/fixture.cpp")
target_link_libraries(dav_core PUBLIC platform httpapi iphlpapi ws2_32)
foreach(app IN ITEMS Gsync Gsync-Server)
    qt_add_executable(${app} WIN32 native_host.cpp startup.cpp ui_tools.cpp desktop_frame.cpp tray_menu.cpp ui.qrc "${RESOURCE_DIR}/${app}.rc")
    target_link_libraries(${app} PRIVATE Qt6::Widgets Qt6::Quick Qt6::QuickControls2 Qt6::Qml Qt6::Concurrent
        wtsapi32 comdlg32 shell32 dwmapi comctl32 gdiplus winhttp)
    set_target_properties(${app} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PACKAGE_DIR}")
endforeach()
set(sync_sources webdav_sync.cpp sync_binding.cpp)
target_sources(Gsync PRIVATE site_icons.cpp image_thumbnail.cpp attachment_preview.cpp client_main.cpp session.cpp hello_binding.cpp ${sync_sources} recovery_view.cpp credential_prompt.cpp library.cpp integrations.cpp bookmark_ai.cpp)
target_include_directories(Gsync PRIVATE "${reader}/gumbo")
target_link_libraries(Gsync PRIVATE vault_core Qt6::Network)
set(service_sources service.cpp service_icons.cpp service_profiles.cpp)
target_sources(Gsync-Server PRIVATE service_main.cpp ${service_sources})
target_link_libraries(Gsync-Server PRIVATE dav_core)

# 图形契约验收使用真实界面和临时加密库；测试程序单独构建，不随发布目录分发。
if(PBSYNC_QT_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test Network)
    # 跨端索引和正文处理使用内存样本，独立于桌面、网络服务和实际保险库。
    enable_testing()
    # 原生目录投影只处理内存条目，验证折叠、身份索引及异常父链。
    add_executable(BookmarkFolderTreeCheck ../tests/bookmark_folder_tree_check.cpp)
    target_link_libraries(BookmarkFolderTreeCheck PRIVATE vault_core)
    add_test(NAME Windows-BookmarkFolderTree COMMAND BookmarkFolderTreeCheck)
    # 只读取临时目录生成的位置记录，不启动界面或访问远端地址。
    add_executable(VaultLocationsCheck ../tests/vault_locations_check.cpp)
    target_include_directories(VaultLocationsCheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(VaultLocationsCheck PRIVATE Qt6::Core vault_core)
    add_test(NAME Windows-VaultLocations COMMAND VaultLocationsCheck)
    # 仅核对服务托盘底图的取样范围，不启动托盘或 HTTP 服务。
    add_executable(ServiceTrayLayersCheck ../tests/service_tray_layers_check.cpp)
    target_include_directories(ServiceTrayLayersCheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(ServiceTrayLayersCheck PRIVATE Qt6::Gui)
    add_test(NAME Windows-ServiceTrayLayers COMMAND ServiceTrayLayersCheck)
    # 只对临时目录使用当前账号的 DPAPI，验证配置拒写和最近使用顺序，不启动监听。
    add_executable(ServiceProfilesCheck service_profiles.cpp ../tests/service_profiles_check.cpp)
    target_include_directories(ServiceProfilesCheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(ServiceProfilesCheck PRIVATE Qt6::Core vault_core)
    add_test(NAME Windows-ServiceProfiles COMMAND ServiceProfilesCheck)
    # 只在临时目录测试共享名的持久化与并发基线，不注册 HTTP 监听前缀。
    add_executable(SharedDirectoriesCheck ../tests/shared_directories_check.cpp)
    target_link_libraries(SharedDirectoriesCheck PRIVATE Qt6::Core dav_core shell32)
    add_test(NAME Windows-SharedDirectories COMMAND SharedDirectoriesCheck)
    # 仅解析合成 HTML，不访问站点或读取实际收藏。
    add_executable(SiteIconsCheck site_icons.cpp image_thumbnail.cpp ../tests/site_icons_check.cpp)
    target_include_directories(SiteIconsCheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${reader}/gumbo")
    target_link_libraries(SiteIconsCheck PRIVATE Qt6::Core Qt6::Gui Qt6::Network vault_core)
    add_test(NAME Windows-SiteIcons COMMAND SiteIconsCheck)
    # 合成内存 PNG 覆盖不同用途的尺寸约束，不依赖图形桌面或临时明文图片。
    add_executable(ImageThumbnailCheck image_thumbnail.cpp ../tests/image_thumbnail_check.cpp)
    target_include_directories(ImageThumbnailCheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(ImageThumbnailCheck PRIVATE Qt6::Gui)
    add_test(NAME Windows-ImageThumbnail COMMAND ImageThumbnailCheck)
    # 使用合成网址核对筛选缓存及刷新后的勾选范围，不访问真实收藏。
    add_executable(BookmarkPickerCheck ../tests/bookmark_picker_check.cpp)
    target_link_libraries(BookmarkPickerCheck PRIVATE Qt6::Qml)
    add_test(NAME Windows-BookmarkPicker COMMAND BookmarkPickerCheck "${CMAKE_CURRENT_SOURCE_DIR}/qml/BookmarkPageFilter.js")
    # 在 Qt 自带的脚本引擎中检查阅读摘要与请求文本，全程使用内存样本。
    add_executable(AITextCheck ../tests/ai_text_check.cpp)
    target_include_directories(AITextCheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(AITextCheck PRIVATE Qt6::Qml)
    add_test(NAME Windows-AIText COMMAND AITextCheck "${CMAKE_CURRENT_SOURCE_DIR}/qml/AIClassification.js"
             "${CMAKE_CURRENT_SOURCE_DIR}/qml/AIModelNames.js")
    # 使用内存对象服务和临时 SQL 库核对条件读取、代次回退及双向交换回执。
    add_executable(RemoteManifestCheck ../tests/remote_manifest_check.cpp)
    target_link_libraries(RemoteManifestCheck PRIVATE vault_core Qt6::Core)
    add_test(NAME SharedCore-Manifest COMMAND RemoteManifestCheck)
    add_executable(SharedCoreCheck ../tests/shared_core_check.cpp)
    target_include_directories(SharedCoreCheck PRIVATE "${reader}/include")
    target_link_libraries(SharedCoreCheck PRIVATE vault_core)
    foreach(contract IN ITEMS lookup reading markdown wire html sync webbody davlisting)
        add_test(NAME SharedCore-${contract} COMMAND SharedCoreCheck ${contract})
    endforeach()
    qt_add_executable(QtWindowsCheck site_icons.cpp image_thumbnail.cpp attachment_preview.cpp ../tests/qt_windows_check.cpp ../tests/qt_dialog_checks.cpp ../tests/qt_ai_checks.cpp session.cpp recovery_view.cpp credential_prompt.cpp integrations.cpp library.cpp bookmark_ai.cpp
        ${sync_sources} hello_binding.cpp ../tests/qt_sync_checks.cpp ../tests/qt_service_checks.cpp
        ${service_sources} startup.cpp ui_tools.cpp desktop_frame.cpp tray_menu.cpp ui.qrc)
    # 真实点击连接向导时使用与客户端相同的内嵌扩展，宿主仅写入测试进程的隔离注册表。
    target_sources(QtWindowsCheck PRIVATE "${RESOURCE_DIR}/Gsync.rc")
    target_include_directories(QtWindowsCheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${reader}/gumbo")
    target_link_libraries(QtWindowsCheck PRIVATE Qt6::Test Qt6::Widgets Qt6::Quick Qt6::QuickControls2 Qt6::Network
        Qt6::Concurrent vault_core dav_core comdlg32)
    add_custom_command(TARGET QtWindowsCheck POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:Qt6::Test>" "$<TARGET_FILE_DIR:QtWindowsCheck>")
    add_executable(BookmarkAICheck ../tests/bookmark_ai_check.cpp)
    add_executable(RemoteVaultCheck ../tests/remote_vault_check.cpp)
    # 只有此独立测试程序使用内存中的 Passport 替身。客户端和界面验收均链接真实的系统实现。
    add_executable(HelloBindingCheck hello_binding.cpp ../tests/hello_binding_check.cpp)
    target_include_directories(HelloBindingCheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HelloBindingCheck PRIVATE Qt6::Core vault_core)
    add_dependencies(QtWindowsCheck HelloBindingCheck)
    target_include_directories(BookmarkAICheck PRIVATE "${reader}/include")
    target_link_libraries(BookmarkAICheck PRIVATE vault_core)
    target_link_libraries(RemoteVaultCheck PRIVATE vault_core)
    if(MINGW)
        target_link_options(BookmarkAICheck PRIVATE -municode)
        target_link_options(RemoteVaultCheck PRIVATE -municode)
    endif()
endif()
