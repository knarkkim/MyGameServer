cmake_minimum_required(VERSION 3.25)
project(IocpServer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 소스 파일은 UTF-8(BOM 없음)로 저장한다. MSVC는 기본으로 시스템 코드 페이지(한국어 Windows = CP949)로 읽어서
# 한글 주석이 깨지거나(C4819), 줄 끝의 한글이 줄바꿈을 먹어 다음 줄이 주석이 되는 문제가 생긴다.
if(MSVC)
    add_compile_options(/utf-8)

    # Release에도 PDB를 만든다 (프로파일러 함수 이름, 크래시 덤프 분석용). 최적화 옵션은 그대로
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,Release,RelWithDebInfo>:ProgramDatabase>")
    # /DEBUG를 켜면 링커가 /OPT:REF, /OPT:ICF를 끄므로 다시 켠다 (exe가 PDB 없는 Release와 같게)
    add_link_options("$<$<CONFIG:Release>:/DEBUG:FULL>" "$<$<CONFIG:Release>:/OPT:REF>" "$<$<CONFIG:Release>:/OPT:ICF>")
endif()

option(IOCPSERVER_BUILD_TESTS "Build test projects" ON)

# 여러 프로젝트가 함께 쓰는 vcpkg 패키지는 여기서 한 번 찾는다 (각 프로젝트는 target_link_libraries만)
#   nlohmann_json : GameServer(ServerConfig), BotClient(설정 파일 예정)
find_package(nlohmann_json CONFIG REQUIRED)

add_subdirectory(CoreLib)
add_subdirectory(Logging)
add_subdirectory(NetRuntime)
add_subdirectory(MetricsLib)
add_subdirectory(GameShared)
add_subdirectory(GameServer)
add_subdirectory(BotClient)

if(IOCPSERVER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(CoreLibTests)
endif()
