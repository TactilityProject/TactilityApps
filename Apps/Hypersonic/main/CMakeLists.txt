include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

file(GLOB_RECURSE SOURCE_FILES Source/*.c*)
file(GLOB_RECURSE GFX_FILES ../../../Libraries/Gfx/Source/*.c*)
set(BLEEP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../../Libraries/Bleep)
file(GLOB BLEEP_FILES ${BLEEP_DIR}/Source/*.cpp)
set(UNIT_JOYSTICK_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../../Libraries/M5UnitModules)
# UnitJoystick2.cpp logs through esp_log.h, which the host SDK doesn't ship. On the simulator the
# Grove lookup simply finds nothing, so only the firmware builds compile the driver.
set(UNIT_JOYSTICK_FILES)
if (ESP_PLATFORM)
    list(APPEND UNIT_JOYSTICK_FILES ${UNIT_JOYSTICK_DIR}/Source/UnitJoystick2.cpp)
endif()

tactility_component_register(
    SRCS ${SOURCE_FILES} ${GFX_FILES} ${BLEEP_FILES} ${UNIT_JOYSTICK_FILES}
    # graphics-module's headers are an explicit include for host builds: the POSIX SDK target
    # doesn't map REQUIRES to include directories, and Gfx itself is platform-independent.
    INCLUDE_DIRS "Include" ../../../Libraries/Gfx/Include "${BLEEP_DIR}/Include"
                 "${UNIT_JOYSTICK_DIR}/Include"
                 "${TACTILITY_SDK_PATH}/Modules/graphics-module/include"
    REQUIRES graphics-module esp_driver_ppa
)

# ESP-IDF sets COMPONENT_LIB; host (linux/macOS) builds name the library after the project.
if (NOT DEFINED COMPONENT_LIB)
    set(COMPONENT_LIB ${PROJECT_NAME})
endif()
# The firmware's sdkconfig builds apps with -Og. The game and the software scaler are CPU bound
# on S3, so use the optimiser like Doom and Voidskim do.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
