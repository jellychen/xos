cmake_minimum_required(VERSION 3.20)
project(StoreDbInstalledConsumer LANGUAGES CXX)

find_package(NXRStoreDb 0.1 CONFIG REQUIRED)
add_executable(store_db_installed_example ../db-example.cc)
target_link_libraries(store_db_installed_example PRIVATE NXR::store_db)

enable_testing()
add_test(NAME store_db_installed_example COMMAND store_db_installed_example)
