function(add_organicmaps_library)
    set(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0)
    find_library(OM_EGL EGL REQUIRED)
    find_library(OM_GLES GLESv2 REQUIRED)

    # Use Drape's existing Sailfish GLES 3 flag
    target_compile_definitions(drape PRIVATE OMIM_OS_SAILFISH)

    # Storage lives on the engine thread and Qt's default GuiThread posts to
    # QCoreApplication instead which breaks the downloader's thread check.
    set(request "${OMIM_ROOT}/libs/platform/http_request.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${request}")
    file(READ "${request}" source)
    string(REPLACE "platform::GuiThread().Push(" "GetPlatform().RunTask(Platform::Thread::Gui, " source "${source}")
    file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/http_request.cpp" CONTENT "${source}" @ONLY)
    set_source_files_properties("${request}" TARGET_DIRECTORY platform PROPERTIES HEADER_FILE_ONLY ON)
    target_sources(platform PRIVATE "${CMAKE_BINARY_DIR}/http_request.cpp")

    add_library(organicmaps SHARED
        ${root}/src/organicmaps.cpp
        ${root}/src/display.cpp
    )

    target_include_directories(organicmaps PUBLIC ${root}/include PRIVATE ${OMIM_ROOT}/3party/boost_headers ${OMIM_ROOT} ${OMIM_ROOT}/libs)
    target_link_libraries(organicmaps PRIVATE map Qt6::Core PkgConfig::GLIB ${OM_EGL} ${OM_GLES})
    target_compile_definitions(organicmaps PRIVATE OMIM_OS_SAILFISH)
    target_compile_options(organicmaps PRIVATE -fvisibility=default)

    set_target_properties(organicmaps PROPERTIES
        UNITY_BUILD OFF
        VERSION "${LIBORGANICMAPS_VERSION}"
        SOVERSION 1
        CXX_VISIBILITY_PRESET default
    )

    target_link_options(organicmaps PRIVATE -Wl,--exclude-libs,ALL -Wl,-z,defs)
endfunction()

cmake_language(DEFER CALL add_organicmaps_library)
