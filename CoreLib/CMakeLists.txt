add_library(CoreLib STATIC
    CoreLib.cpp
    ILogger.h
    IocpCore.cpp
    IocpEvent.cpp
    Listener.cpp
    LogMessage.hpp
    NetAddress.cpp
    RecvBuffer.cpp
    Session.cpp
    SendBuffer.cpp
    Service.cpp
    SocketUtils.cpp
    ThreadManager.cpp
 "SessionPool.h" "SessionPool.cpp")

 target_compile_features(CoreLib PUBLIC cxx_std_20)

 if(MSVC)
    target_compile_options(CoreLib
        PUBLIC
            /utf-8
        PRIVATE
            /W4
    )
endif()

target_precompile_headers(CoreLib
    PRIVATE
        pch.h
)

target_include_directories(CoreLib
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(CoreLib
    PUBLIC
        ws2_32
)

#add_custom_command(TARGET CoreLib POST_BUILD
#    COMMAND ${CMAKE_COMMAND} -E copy_if_different
#        "$<TARGET_FILE:CoreLib>"
#        "${CMAKE_CURRENT_SOURCE_DIR}/../../KnarkServer/Lib/$<CONFIG>/"
#)
