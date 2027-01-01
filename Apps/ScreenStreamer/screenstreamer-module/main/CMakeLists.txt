include("$ENV{TACTILITY_SDK_PATH}/TactilitySDK.cmake")

get_filename_component(TT_SDK_ROOT "$ENV{TACTILITY_SDK_PATH}" ABSOLUTE)

file(GLOB_RECURSE SOURCE_FILES Source/*.c*)

set(USB_DEVICE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/usb_device")
set(LZ4_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/lz4_block")
set(GFX_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../Libraries/Gfx")
set(USB_DEVICE_SOURCES
    "${USB_DEVICE_DIR}/src/core/device.cpp"
    "${USB_DEVICE_DIR}/src/core/descriptors.cpp"
    "${USB_DEVICE_DIR}/src/dwc2/dcd.cpp"
    "${USB_DEVICE_DIR}/src/vendor/vendor.cpp"
    "${USB_DEVICE_DIR}/src/uac/uac.cpp"
    "${USB_DEVICE_DIR}/src/hid/hid.cpp"
    "${LZ4_DIR}/lz4_block.c"
)
# Off-screen drawing for the waiting and menu screens. Target/DisplaySink/Tga/Canvas are not
# needed because the module presents its own PixelBuffer through the panel's PPA client.
set(GFX_SOURCES
    "${GFX_DIR}/Source/Surface.cpp"
    "${GFX_DIR}/Source/Images.cpp"
    "${GFX_DIR}/Source/Text.cpp"
    "${GFX_DIR}/Source/Fonts.cpp"
    "${GFX_DIR}/Source/FontDisplay.cpp"
    "${GFX_DIR}/Source/FontTerminus16.cpp"
)

tactility_component_register(
    SRCS ${SOURCE_FILES} ${USB_DEVICE_SOURCES} ${GFX_SOURCES}
    INCLUDE_DIRS
        ../../common
        "${USB_DEVICE_DIR}/inc"
        "${USB_DEVICE_DIR}/src/core"
        "${LZ4_DIR}"
        "${GFX_DIR}/Include"
        "${TT_SDK_ROOT}/Modules/jpeg-module/include"
        "${TT_SDK_ROOT}/Modules/graphics-module/include"
    REQUIRES jpeg-module graphics-module
    PRIV_REQUIRES esp_hal_usb esp_hw_support esp_mm hal soc esp_timer esp_driver_jpeg esp_driver_ppa driver
)
