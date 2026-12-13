cmake_minimum_required(VERSION 3.14)
project(vyshmarket-orders CXX)

find_package(userver COMPONENTS core postgresql rabbitmq REQUIRED)

add_executable(${PROJECT_NAME}
    src/main.cpp
    src/handlers.cpp
    src/auth.cpp
    src/cancel.cpp
    src/seller.cpp
    src/messaging.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE src)
target_link_libraries(${PROJECT_NAME} PRIVATE userver::core userver::postgresql userver::rabbitmq)
