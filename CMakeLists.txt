cmake_minimum_required(VERSION 3.10)
project(optimizer)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(${CMAKE_SOURCE_DIR}/include)

add_executable(optimizer
    src/main.cpp
    src/MemoryMonitor.cpp
    src/Logger.cpp
    src/ProcessMonitor.cpp
    src/DecisionEngine.cpp
    src/ProcessController.cpp
    src/NativeMessenger.cpp
)

target_link_libraries(optimizer psapi User32 Shell32 ole32 oleaut32 oleacc uuid)
