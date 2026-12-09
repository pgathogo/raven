cmake_minimum_required(VERSION 3.15)

#set(CMAKE_CXX_COMPLIER "C:/mingw64/bin/g++.exe")

string(REGEX REPLACE "/W[3|4]" "/w" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

set(MSVS_BUILD_NUM "14.51.36231")

set(CMAKE_CXX_COMPILER "C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/${MSVS_BUILD_NUM}/bin/Hostx64/x64/cl.exe")

project(clusterman VERSION 0.1 LANGUAGES CXX)

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_BUILD_TYPE Release)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(rave_framework_INCLUDE_DIRS "../../../rave/framework")
set(rave_security_INCLUDE_DIRS "../../../rave/security")

set(postgreSQL_ROOT "C:/Program Files/PostgreSQL/9.5")
find_package(PostgreSQL REQUIRED)

include_directories(${PostgreSQL_INCLUDE_DIRS})
link_directories(${PostgreSQL_LIBRARY_DIRS})

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network)

set(UTILS_DIR "../../../rave/utils")
set(CODEX_DIR "../../../rave/codex")
set(NETWORK_DIR "../../../rave/Network")


set(PROJECT_SOURCES
        main.cpp
        mainwindow.cpp
        mainwindow.h
        mainwindow.ui
        cluster.h
        cluster.cpp
        clusterbrowser.h
        clusterbrowser.cpp
        clusterbrowser.ui
        server.h
        server.cpp
        database.h
        database.cpp
        station.h
        station.cpp
        audiostore.h
        audiostore.cpp
        storagedisk.h
        storagedisk.cpp
        audiofolder.h
        audiofolder.cpp
        stationsetup.h
        stationsetup.cpp
        clustermanagerdlg.h
        clustermanagerdlg.cpp
        clusterform.h
        clusterform.cpp
        stationform.h
        stationform.cpp
        confignode.h
        server.h
        server.cpp
        serverform.h
        serverform.cpp
        storagediskform.h
        storagediskform.cpp
        audiofolderform.h
        audiofolderform.cpp
        audiofolderform.ui
        clusterman.qrc
        useraccessform.h
        useraccessform.cpp
        useraccessform.ui
        useraccess.h
        useraccess.cpp
        clustercontroller.h
        clustercontroller.cpp
        dbconnections.h
        secretbox.h
        passwordkeyui.h

        ${NETWORK_DIR}/clientsocket.h
        ${NETWORK_DIR}/clientsocket.cpp
        ${NETWORK_DIR}/serversocket.cpp
        ${NETWORK_DIR}/serversocket.cpp
        ${NETWORK_DIR}/requestresponsemanager.h
        ${NETWORK_DIR}/requestresponsemanager.cpp
        ${NETWORK_DIR}/request_response_handler.h
        ${NETWORK_DIR}/request_response_handler.cpp
        ${NETWORK_DIR}/message.h
        ${NETWORK_DIR}/message.cpp

        ${rave_security_INCLUDE_DIRS}/authentication.h
        ${rave_security_INCLUDE_DIRS}/authentication.cpp
        ${rave_security_INCLUDE_DIRS}/baserole.h
        ${rave_security_INCLUDE_DIRS}/baserole.cpp
        ${rave_security_INCLUDE_DIRS}/rolemember.h
        ${rave_security_INCLUDE_DIRS}/rolemember.cpp
        ${rave_security_INCLUDE_DIRS}/roleuser.h
        ${rave_security_INCLUDE_DIRS}/roleuser.cpp
        ${rave_security_INCLUDE_DIRS}/role.h
        ${rave_security_INCLUDE_DIRS}/role.cpp
        ${rave_security_INCLUDE_DIRS}/user.h
        ${rave_security_INCLUDE_DIRS}/user.cpp
        ${rave_security_INCLUDE_DIRS}/userbrowser.h
        ${rave_security_INCLUDE_DIRS}/userbrowser.cpp
        ${rave_security_INCLUDE_DIRS}/roleform.h
        ${rave_security_INCLUDE_DIRS}/roleform.cpp
        ${rave_security_INCLUDE_DIRS}/userform.h
        ${rave_security_INCLUDE_DIRS}/userform.cpp
        ${rave_security_INCLUDE_DIRS}/content.h
        ${rave_security_INCLUDE_DIRS}/content.cpp
        ${rave_security_INCLUDE_DIRS}/contentform.h
        ${rave_security_INCLUDE_DIRS}/contentform.cpp
        ${rave_security_INCLUDE_DIRS}/contentform.ui
        ${rave_security_INCLUDE_DIRS}/contentdetailform.h
        ${rave_security_INCLUDE_DIRS}/contentdetailform.cpp
        ${rave_security_INCLUDE_DIRS}/loginform.h
        ${rave_security_INCLUDE_DIRS}/loginform.cpp
        ${rave_security_INCLUDE_DIRS}/userconfig.h
        ${rave_security_INCLUDE_DIRS}/userconfig.cpp

        ${rave_framework_INCLUDE_DIRS}/baseentity.cpp
        ${rave_framework_INCLUDE_DIRS}/baseentitydetaildlg.h
        ${rave_framework_INCLUDE_DIRS}/baseentitydetaildlg.cpp
        ${rave_framework_INCLUDE_DIRS}/baseentitybrowserdlg.h
        ${rave_framework_INCLUDE_DIRS}/baseentitybrowserdlg.cpp
        ${rave_framework_INCLUDE_DIRS}/letterfilterwidget.h
        ${rave_framework_INCLUDE_DIRS}/letterfilterwidget.cpp
        ${rave_framework_INCLUDE_DIRS}/baseentitydetaildlg.cpp
        ${rave_framework_INCLUDE_DIRS}/manytomanybrowser.h
        ${rave_framework_INCLUDE_DIRS}/manytomanybrowser.cpp
        ${rave_framework_INCLUDE_DIRS}/selectclosewidget.h
        ${rave_framework_INCLUDE_DIRS}/selectclosewidget.cpp
        ${rave_framework_INCLUDE_DIRS}/picklistbrowser.h
        ${rave_framework_INCLUDE_DIRS}/picklistbrowser.cpp
        ${rave_framework_INCLUDE_DIRS}/manytomany.h
        ${rave_framework_INCLUDE_DIRS}/manytomany.cpp
        ${rave_framework_INCLUDE_DIRS}/typeexclusion.h
        ${rave_framework_INCLUDE_DIRS}/typeexclusion.cpp
        ${rave_framework_INCLUDE_DIRS}/entityfields.h
        ${rave_framework_INCLUDE_DIRS}/entityfields.cpp
        ${rave_framework_INCLUDE_DIRS}/dataprovider.h
        ${rave_framework_INCLUDE_DIRS}/dataprovider.cpp
        ${rave_framework_INCLUDE_DIRS}/databaseconnector.cpp
        ${rave_framework_INCLUDE_DIRS}/databasemanager.cpp
        ${rave_framework_INCLUDE_DIRS}/ravenexception.h
        ${rave_framework_INCLUDE_DIRS}/ravenexception.cpp
        ${rave_framework_INCLUDE_DIRS}/entitydatamodel.h
        ${rave_framework_INCLUDE_DIRS}/entitydatamodel.cpp
        ${rave_framework_INCLUDE_DIRS}/relationmapper.h
        ${rave_framework_INCLUDE_DIRS}/relationmapper.cpp
        ${rave_framework_INCLUDE_DIRS}/logger.h
        ${rave_framework_INCLUDE_DIRS}/logger.cpp
        ${rave_framework_INCLUDE_DIRS}/ravensetup.h
        ${rave_framework_INCLUDE_DIRS}/ravensetup.cpp
        ${rave_framework_INCLUDE_DIRS}/audio_store.h
        ${rave_framework_INCLUDE_DIRS}/audio_store.cpp


        ${UTILS_DIR}/notificationbar.h
        ${UTILS_DIR}/notificationbar.cpp
        ${UTILS_DIR}/notificationitem.h
        ${UTILS_DIR}/notificationitem.cpp

)

if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    qt_add_executable(clusterman
        MANUAL_FINALIZATION
        ${PROJECT_SOURCES}
    )
else()
    if(ANDROID)
        add_library(clusterman SHARED
            ${PROJECT_SOURCES}
        )
    else()
        add_executable(clusterman
            ${PROJECT_SOURCES}
        )
    endif()
endif()

set(CMAKE_EXE_LINKER_FLAGS "-static")

if (MSVC)
    target_compile_options(clusterman PRIVATE "/W0")
    target_compile_options(clusterman PUBLIC "/wd4716")
    target_compile_options(clusterman PUBLIC "/w34100")
    target_compile_options(clusterman PUBLIC "/w34189")
    target_compile_options(clusterman PUBLIC "/w44996")
    target_compile_options(clusterman PUBLIC "/w44456")
    target_compile_options(clusterman PUBLIC "/w44457")
    target_compile_options(clusterman PUBLIC "/w44458")

    target_compile_options(clusterman PUBLIC "/Zc:__cplusplus")

    target_compile_options(clusterman PUBLIC "/Zc:rvalueCast")
    target_compile_options(clusterman PUBLIC "/Zc:inline")
    target_compile_options(clusterman PUBLIC "/Zc:strictStrings")
    target_compile_options(clusterman PUBLIC "/Zc:throwingNew")
    target_compile_options(clusterman PUBLIC "/Zc:externConstexpr")

#    -permissive-
#    -utf-8

    target_compile_options(clusterman PUBLIC "/EHsc")
 else()
     set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-return-type")
 endif()

target_compile_options(clusterman PRIVATE /MT)
target_link_options(clusterman PRIVATE /INCREMENTAL:NO /NODEFAULTLIB:MSVCRT)

target_link_libraries(clusterman PRIVATE Qt${QT_VERSION_MAJOR}::Widgets)
target_link_libraries(clusterman PRIVATE Qt${QT_VERSION_MAJOR}::Network)

target_link_libraries(clusterman PRIVATE ${PostgreSQL_LIBRARIES})

# Windows CNG (AES-GCM, PBKDF2) and DPAPI, used by secretbox.h
if (WIN32)
    target_link_libraries(clusterman PRIVATE bcrypt crypt32)
endif()

target_include_directories(clusterman PRIVATE ${postgreSQL_INCLUDE_DIRS})
target_include_directories(clusterman PRIVATE ${rave_framework_INCLUDE_DIRS})

#target_link_libraries(Traffik PRIVATE ${LIMEREPORT_LIBRARIES})

link_directories(${rave_framework_INCLUDE_DIRS})
link_directories(${rave_security_INCLUDE_DIRS})

set(sqlite3_INCLUDE_DIR "../../../rave/lib/sqlite3/include")
set(sqlite3_LIBRARY_DIR "../../../rave/lib/sqlite3/lib")

find_library(SQLite3_LIBRARY sqlite3 ${sqlite3_LIBRARY_DIR})

if (SQLite3_LIBRARY)
    message(STATUS "SQLite3 library found!")
endif()

include_directories(${sqlite3_INCLUDE_DIR})
target_link_directories(clusterman PRIVATE ${sqlite3_LIBRARY_DIR})
target_link_libraries(clusterman PRIVATE ${SQLite3_LIBRARY})


set_target_properties(clusterman PROPERTIES
    MACOSX_BUNDLE_GUI_IDENTIFIER my.example.com
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(clusterman)
endif()
