# Module unit tests (not copied into projects). Built alone against the engine core (mealkit_core):
#   cmake -S tests -B build/tests -G Ninja -DMEALKIT_ROOT=<engine folder> -DMEALKIT_HEADLESS_ONLY=ON
#   cmake --build build/tests && build/tests/bin/effects_tests
# Module code is included as in a project, #include "effects/..." (forwarding headers in the build folder).
cmake_minimum_required(VERSION 3.25)
project(effects_tests LANGUAGES CXX)
file(TO_CMAKE_PATH "${MEALKIT_ROOT}" MEALKIT_ROOT)
include(${MEALKIT_ROOT}/cmake/MealKit.cmake)

# This module plus the modules it requires (sibling checkouts by default; -DMODULE_DIRS="a;b" to override)
get_filename_component(module_dir "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
if(NOT MODULE_DIRS)
    set(MODULE_DIRS "${module_dir}" "${module_dir}/../module-tags" "${module_dir}/../module-stats")
endif()
# The combat kit test also needs module-health beside this one (not a requirement of this module) and an engine with the kit
set(combat_kit OFF)
if(EXISTS "${module_dir}/../module-health/sim/HealthSystem.cpp" AND EXISTS "${MEALKIT_ROOT}/tools/kits/combat/game.compose")
    set(combat_kit ON)
    list(APPEND MODULE_DIRS "${module_dir}/../module-health")
endif()
foreach(dir IN LISTS MODULE_DIRS)
    get_filename_component(dir "${dir}" ABSOLUTE)
    file(STRINGS "${dir}/module.txt" name_line REGEX "^name ")
    string(REGEX REPLACE "^name +" "" mod_name "${name_line}")
    file(GLOB_RECURSE module_headers CONFIGURE_DEPENDS "${dir}/sim/*.h" "${dir}/view/*.h")
    foreach(h IN LISTS module_headers)
        file(RELATIVE_PATH rel "${dir}" "${h}")
        file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/inc/${mod_name}/${rel}" CONTENT "#include \"${h}\"\n" @ONLY)
    endforeach()
endforeach()

# The registered systems, wired by the engine's combat kit (tools/kits/combat)
add_executable(effects_tests Tests.cpp "${module_dir}/sim/EffectsSystem.cpp")
if(combat_kit)
    target_sources(effects_tests PRIVATE "${module_dir}/../module-health/sim/HealthSystem.cpp")
    target_compile_definitions(effects_tests PRIVATE COMBAT_KIT_DIR="${MEALKIT_ROOT}/tools/kits/combat")
endif()
target_link_libraries(effects_tests PRIVATE mealkit_core)
target_include_directories(effects_tests PRIVATE "${CMAKE_BINARY_DIR}/inc")
