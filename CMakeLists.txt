cmake_minimum_required(VERSION 3.24)
project(MegaDormitory VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(MEGA_SANITIZE "Enable address and undefined behavior sanitizers" OFF)
find_package(Vulkan REQUIRED)
find_package(glfw3 3.3 REQUIRED)
find_package(PkgConfig REQUIRED)
find_package(ZLIB REQUIRED)
pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)
add_library(mega_world src/world.cpp src/economy.cpp src/society.cpp src/persistence.cpp src/vehicles.cpp src/routines.cpp src/customization.cpp src/movement.cpp src/construction.cpp src/medicine.cpp src/operations.cpp src/transport.cpp src/office.cpp src/combat.cpp src/governance.cpp src/repairs.cpp src/housing_work.cpp src/social.cpp src/administration.cpp src/companies.cpp src/emergencies.cpp src/browser_import.cpp src/personal_items.cpp src/airborne.cpp src/washing.cpp src/autonomy.cpp src/structures.cpp src/roads.cpp src/vehicle_services.cpp src/equity.cpp src/security.cpp src/queues.cpp src/death_reporting.cpp src/households.cpp src/education.cpp src/prison_rescues.cpp src/fire_spread.cpp src/fire_transport.cpp src/storage.cpp src/crew_contracts.cpp src/estates.cpp src/communication.cpp src/social_decisions.cpp src/social_history.cpp src/daily_plans.cpp src/household_supplies.cpp src/lifecycle.cpp src/lifecycle_import.cpp)
target_include_directories(mega_world PUBLIC include PRIVATE third_party)
target_link_libraries(mega_world PRIVATE PkgConfig::ZSTD ZLIB::ZLIB)
target_compile_options(mega_world PRIVATE -Wall -Wextra -Wpedantic)
if(MEGA_SANITIZE)
  target_compile_options(mega_world PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(mega_world PUBLIC -fsanitize=address,undefined)
endif()
find_program(GLSLC glslc REQUIRED)
foreach(SHADER scene.vert scene.frag shadow.vert shadow.frag pressure.comp skin.comp)
  add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/shaders/${SHADER}.spv
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/shaders
    COMMAND ${GLSLC} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${SHADER} -o ${CMAKE_CURRENT_BINARY_DIR}/shaders/${SHADER}.spv
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${SHADER})
  list(APPEND SPIRV ${CMAKE_CURRENT_BINARY_DIR}/shaders/${SHADER}.spv)
endforeach()
add_custom_target(mega_shaders DEPENDS ${SPIRV})
add_library(mega_assets src/assets.cpp src/characters.cpp)
target_include_directories(mega_assets PUBLIC include PRIVATE third_party)
find_package(Threads REQUIRED)
add_library(mega_presentation src/audio.cpp src/preferences.cpp)
target_include_directories(mega_presentation PUBLIC include PRIVATE third_party)
target_link_libraries(mega_presentation PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
target_compile_options(mega_presentation PRIVATE -Wall -Wextra -Wpedantic)
if(MEGA_SANITIZE)
  target_compile_options(mega_presentation PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(mega_presentation PUBLIC -fsanitize=address,undefined)
endif()
add_executable(mega_dormitory src/main.cpp src/renderer.cpp src/gpu_skinning.cpp src/ui.cpp src/application.cpp)
target_include_directories(mega_dormitory PRIVATE third_party)
target_link_libraries(mega_dormitory PRIVATE mega_world mega_assets mega_presentation Vulkan::Vulkan glfw)
target_compile_definitions(mega_dormitory PRIVATE MEGA_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/assets" MEGA_SHADERS="${CMAKE_CURRENT_BINARY_DIR}/shaders" MEGA_PROJECT="${CMAKE_CURRENT_SOURCE_DIR}")
add_dependencies(mega_dormitory mega_shaders)
enable_testing()
add_executable(mega_lifecycle_tests tests/lifecycle_tests.cpp)
target_link_libraries(mega_lifecycle_tests PRIVATE mega_world)
add_test(NAME families_and_lifecycle COMMAND mega_lifecycle_tests)
add_executable(mega_tests tests/world_tests.cpp)
target_link_libraries(mega_tests PRIVATE mega_world)
add_test(NAME world_invariants COMMAND mega_tests)
add_executable(mega_asset_tests tests/asset_tests.cpp)
target_include_directories(mega_asset_tests PRIVATE third_party)
target_link_libraries(mega_asset_tests PRIVATE mega_assets)
target_compile_definitions(mega_asset_tests PRIVATE MEGA_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/assets")
add_test(NAME asset_import COMMAND mega_asset_tests)
if(MEGA_SANITIZE)
  target_compile_options(mega_assets PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(mega_assets PUBLIC -fsanitize=address,undefined)
endif()
add_executable(mega_ui_tests tests/ui_tests.cpp src/ui.cpp)
target_include_directories(mega_ui_tests PRIVATE include third_party)
target_compile_definitions(mega_ui_tests PRIVATE MEGA_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/assets")
target_link_libraries(mega_ui_tests PRIVATE glfw)
if(MEGA_SANITIZE)
  target_compile_options(mega_ui_tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(mega_ui_tests PRIVATE -fsanitize=address,undefined)
endif()
add_test(NAME multilingual_ui COMMAND mega_ui_tests)
add_executable(mega_import_tests tests/import_tests.cpp)
target_include_directories(mega_import_tests PRIVATE third_party)
target_link_libraries(mega_import_tests PRIVATE mega_world ZLIB::ZLIB)
add_test(NAME browser_migration_and_personal_items COMMAND mega_import_tests)

find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME localization_catalogues COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_locales.py)
endif()
option(MEGA_VULKAN_TESTS "Enable display-dependent Vulkan skinning integration checks" OFF)
if(MEGA_VULKAN_TESTS)
  add_test(NAME vulkan_family_lifecycle COMMAND mega_dormitory --playtest-family-lifecycle --width 1000 --height 720)
  set_tests_properties(vulkan_family_lifecycle PROPERTIES ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null" FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
  add_test(NAME vulkan_skinning COMMAND mega_dormitory --skin-test --frames 1 --width 1000 --height 720)
  add_test(NAME vulkan_skinning_software COMMAND mega_dormitory --software --skin-test --frames 1 --width 1000 --height 720)
  add_test(NAME vulkan_autonomy_playthrough COMMAND mega_dormitory --playtest-autonomy --width 1000 --height 720)
  add_test(NAME vulkan_construction_playthrough COMMAND mega_dormitory --playtest-construction --width 1000 --height 720)
  add_test(NAME vulkan_queue_flow COMMAND mega_dormitory --playtest-queue-flow --frames 1800 --width 1000 --height 720)
  add_test(NAME vulkan_body_discovery COMMAND mega_dormitory --playtest-body-discovery --frames 600 --width 1000 --height 720)
  add_test(NAME vulkan_crowd_camera COMMAND mega_dormitory --playtest-crowd --frames 180 --width 1000 --height 720)
  add_test(NAME vulkan_security_playthrough COMMAND mega_dormitory --playtest-security --width 1000 --height 720)
  add_test(NAME vulkan_company_playthrough COMMAND mega_dormitory --playtest-company --width 1000 --height 720)
  add_test(NAME vulkan_vehicle_playthrough COMMAND mega_dormitory --playtest-vehicles --width 1000 --height 720)
  add_test(NAME vulkan_household_and_school COMMAND mega_dormitory --playtest-daily-life --width 1000 --height 720)
  add_test(NAME vulkan_prison_rescue COMMAND mega_dormitory --playtest-rescue --width 1000 --height 720)
  add_test(NAME vulkan_chimney_and_cargo COMMAND mega_dormitory --playtest-chimney --width 1000 --height 720)
  add_test(NAME vulkan_fire_spread COMMAND mega_dormitory --playtest-fire-spread --width 1000 --height 720)
  add_test(NAME vulkan_angled_construction COMMAND mega_dormitory --playtest-angled-construction --width 1000 --height 720)
  add_test(NAME vulkan_feedback_polish COMMAND mega_dormitory --playtest-estates --verify-feedback --width 1000 --height 720)
  add_test(NAME vulkan_personal_estates COMMAND mega_dormitory --playtest-estates --width 1000 --height 720)
  add_test(NAME vulkan_cooperative_crew COMMAND mega_dormitory --playtest-crew --width 1000 --height 720)
  add_test(NAME vulkan_household_storage COMMAND mega_dormitory --playtest-storage --width 1000 --height 720)
  set_tests_properties(vulkan_chimney_and_cargo vulkan_feedback_polish vulkan_personal_estates vulkan_cooperative_crew vulkan_household_storage vulkan_household_and_school vulkan_prison_rescue vulkan_fire_spread vulkan_angled_construction vulkan_queue_flow vulkan_body_discovery vulkan_crowd_camera vulkan_security_playthrough vulkan_company_playthrough vulkan_vehicle_playthrough vulkan_construction_playthrough vulkan_skinning vulkan_skinning_software vulkan_autonomy_playthrough PROPERTIES
    ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null"
    FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
endif()

add_executable(mega_physics_tests tests/physics_tests.cpp)
target_link_libraries(mega_physics_tests PRIVATE mega_world)
add_test(NAME persistent_body_physics COMMAND mega_physics_tests)

add_executable(mega_washing_tests tests/washing_tests.cpp)
target_link_libraries(mega_washing_tests PRIVATE mega_world)
add_test(NAME communal_washing COMMAND mega_washing_tests)

add_executable(mega_autonomy_tests tests/autonomy_tests.cpp)
target_link_libraries(mega_autonomy_tests PRIVATE mega_world)
add_test(NAME resident_autonomy COMMAND mega_autonomy_tests)

add_executable(mega_structure_tests tests/structure_tests.cpp)
target_link_libraries(mega_structure_tests PRIVATE mega_world)
add_test(NAME flexible_construction COMMAND mega_structure_tests)

add_executable(mega_traffic_tests tests/traffic_tests.cpp)
target_link_libraries(mega_traffic_tests PRIVATE mega_world)
add_test(NAME vehicle_traffic COMMAND mega_traffic_tests)

add_executable(mega_capital_tests tests/capital_tests.cpp)
target_link_libraries(mega_capital_tests PRIVATE mega_world)
add_test(NAME company_capital_and_expansion COMMAND mega_capital_tests)

add_executable(mega_security_tests tests/security_tests.cpp)
target_link_libraries(mega_security_tests PRIVATE mega_world)
add_test(NAME evidence_and_custody COMMAND mega_security_tests)

add_executable(mega_queue_tests tests/queue_tests.cpp)
target_link_libraries(mega_queue_tests PRIVATE mega_world)
add_test(NAME queue_flow_and_departures COMMAND mega_queue_tests)

add_executable(mega_education_tests tests/education_tests.cpp)
target_link_libraries(mega_education_tests PRIVATE mega_world)
add_test(NAME education_and_training COMMAND mega_education_tests)

add_executable(mega_fire_tests tests/fire_tests.cpp)
target_link_libraries(mega_fire_tests PRIVATE mega_world)
add_test(NAME fire_spread_and_property COMMAND mega_fire_tests)

add_executable(mega_storage_tests tests/storage_tests.cpp)
target_link_libraries(mega_storage_tests PRIVATE mega_world)
add_test(NAME household_storage_and_property COMMAND mega_storage_tests)

add_executable(mega_crew_tests tests/crew_tests.cpp)
target_link_libraries(mega_crew_tests PRIVATE mega_world)
add_test(NAME cooperative_construction_contracts COMMAND mega_crew_tests)

# A relocatable Linux package keeps runtime data beside the executable; saves live in user data.
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/package/runtime-layout.json CONTENT "{\"layout\":1,\"name\":\"Mega Dormitory\",\"version\":\"${PROJECT_VERSION}\",\"channel\":\"development\"}\n")
install(TARGETS mega_dormitory RUNTIME DESTINATION .)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/package/runtime-layout.json DESTINATION .)
install(DIRECTORY third_party/ DESTINATION docs/third_party FILES_MATCHING PATTERN "*.LICENSE" PATTERN "*manifest.json" PATTERN "asset-decoders.json")
install(DIRECTORY assets DESTINATION . PATTERN "__pycache__" EXCLUDE)
install(FILES ${SPIRV} DESTINATION shaders)
install(FILES README.md DESTINATION .)
install(DIRECTORY docs DESTINATION .)
set(CPACK_GENERATOR TGZ)
set(CPACK_PACKAGE_NAME mega-dormitory)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Mega Dormitory native development build")
set(CPACK_PACKAGE_FILE_NAME "mega-dormitory-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
include(CPack)

add_executable(mega_runtime_tests tests/runtime_tests.cpp)
target_link_libraries(mega_runtime_tests PRIVATE mega_world)
add_test(NAME relocatable_runtime_paths COMMAND mega_runtime_tests)

add_executable(mega_estate_tests tests/estate_tests.cpp)
target_link_libraries(mega_estate_tests PRIVATE mega_world)
add_test(NAME personal_estates_and_inheritance COMMAND mega_estate_tests)

add_executable(mega_presentation_tests tests/presentation_tests.cpp)
target_link_libraries(mega_presentation_tests PRIVATE mega_presentation)
add_test(NAME audio_and_preferences COMMAND mega_presentation_tests)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_test(NAME native_audio_output COMMAND mega_presentation_tests --device null)
  set_tests_properties(native_audio_output PROPERTIES SKIP_RETURN_CODE 77)
endif()

add_executable(mega_feedback_tests tests/feedback_tests.cpp)
target_link_libraries(mega_feedback_tests PRIVATE mega_world)
add_test(NAME presentation_events_and_pickup COMMAND mega_feedback_tests)

add_executable(mega_fire_transport_tests tests/fire_transport_tests.cpp)
target_include_directories(mega_fire_transport_tests PRIVATE third_party)
target_link_libraries(mega_fire_transport_tests PRIVATE mega_world)
add_test(NAME vertical_fire_smoke_and_cargo COMMAND mega_fire_transport_tests)

add_executable(mega_social_tests tests/social_tests.cpp)
target_include_directories(mega_social_tests PRIVATE third_party)
target_link_libraries(mega_social_tests PRIVATE mega_world)
add_test(NAME social_encounter_memory COMMAND mega_social_tests)

if(MEGA_VULKAN_TESTS)
  add_test(NAME vulkan_social_history COMMAND mega_dormitory --demo --floors 20 --population 40 --panel social --frames 3 --menu-scroll 920 --width 1000 --height 720)
  set_tests_properties(vulkan_social_history PROPERTIES
    ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null"
    FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
endif()

if(MEGA_VULKAN_TESTS)
  add_test(NAME vulkan_body_control_transitions COMMAND mega_dormitory --playtest-body-control --width 1000 --height 720)
  set_tests_properties(vulkan_body_control_transitions PROPERTIES
    ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null"
    FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
endif()

if(MEGA_VULKAN_TESTS)
  add_test(NAME vulkan_custody_cell_interaction COMMAND mega_dormitory --playtest-security --verify-custody-control --width 1000 --height 720)
  set_tests_properties(vulkan_custody_cell_interaction PROPERTIES
    ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null"
    FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
endif()

add_executable(mega_information_tests tests/information_tests.cpp)
target_include_directories(mega_information_tests PRIVATE third_party)
target_link_libraries(mega_information_tests PRIVATE mega_world)
add_test(NAME social_information_channels COMMAND mega_information_tests)

if(MEGA_VULKAN_TESTS)
  add_test(NAME vulkan_information_delivery COMMAND mega_dormitory --playtest-information --width 1000 --height 720)
  set_tests_properties(vulkan_information_delivery PROPERTIES
    ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null"
    FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
endif()

add_executable(mega_decision_tests tests/decision_tests.cpp)
target_include_directories(mega_decision_tests PRIVATE third_party)
target_link_libraries(mega_decision_tests PRIVATE mega_world)
add_test(NAME personality_and_social_choices COMMAND mega_decision_tests)

if(MEGA_VULKAN_TESTS)
  add_test(NAME vulkan_personality_choices COMMAND mega_dormitory --playtest-decisions --width 1000 --height 720)
  set_tests_properties(vulkan_personality_choices PROPERTIES
    ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null"
    FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
endif()

add_executable(mega_history_tests tests/history_tests.cpp)
target_include_directories(mega_history_tests PRIVATE third_party)
target_link_libraries(mega_history_tests PRIVATE mega_world)
add_test(NAME private_social_history COMMAND mega_history_tests)

if(MEGA_VULKAN_TESTS)
  add_test(NAME vulkan_social_history_journey COMMAND mega_dormitory --playtest-social-history --width 1000 --height 720)
  set_tests_properties(vulkan_social_history_journey PROPERTIES
    ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null"
    FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
endif()

add_executable(mega_daily_plan_tests tests/daily_plan_tests.cpp)
target_link_libraries(mega_daily_plan_tests PRIVATE mega_world)
target_include_directories(mega_daily_plan_tests PRIVATE third_party)
add_test(NAME daily_resident_plans COMMAND mega_daily_plan_tests)

if(MEGA_VULKAN_TESTS)
  add_test(NAME vulkan_daily_planning COMMAND mega_dormitory --playtest-daily-plan --width 1000 --height 720)
  set_tests_properties(vulkan_daily_planning PROPERTIES TIMEOUT 180
    ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null"
    FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
endif()

add_executable(mega_coordination_tests tests/coordination_tests.cpp)
target_link_libraries(mega_coordination_tests PRIVATE mega_world)
target_include_directories(mega_coordination_tests PRIVATE third_party)
add_test(NAME household_provisioning_and_care COMMAND mega_coordination_tests)

if(MEGA_VULKAN_TESTS)
  add_test(NAME vulkan_household_care COMMAND mega_dormitory --playtest-household-care --width 1000 --height 720)
  set_tests_properties(vulkan_household_care PROPERTIES TIMEOUT 180
    ENVIRONMENT "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation;MEGA_AUDIO_DEVICE=null"
    FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
endif()
