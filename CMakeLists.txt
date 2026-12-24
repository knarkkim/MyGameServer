cmake_minimum_required(VERSION 3.20)
project(IocpServer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(src/echo_server)
add_subdirectory(src/echo_client)
