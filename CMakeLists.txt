cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "0.1.0")
option(INK_TRAIL_QEMU "Use a console smoke test in place of the physical panel" OFF)
option(INK_TRAIL_SWAP_KEYS "Exchange the left and right extension switches" OFF)
option(INK_TRAIL_CALIBRATION "Display the static board alignment pattern" OFF)
option(INK_TRAIL_UVC "Build optional USB MJPEG camera output (requires PSRAM)" OFF)
if(INK_TRAIL_UVC)
    if(INK_TRAIL_QEMU OR INK_TRAIL_CALIBRATION)
        message(FATAL_ERROR "USB output is only available for the board game build")
    endif()
    list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/extras/ink_video")
    set(COMPONENTS main ink_video)
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.defaults.uvc")
elseif(INK_TRAIL_QEMU)
    # The diagnostic renderer uses internal RAM; this QEMU machine has no Quad PSRAM.
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.defaults.qemu")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
if(INK_TRAIL_UVC)
    idf_build_set_property(DEPENDENCIES_LOCK "${CMAKE_CURRENT_LIST_DIR}/dependencies.uvc.lock")
else()
    idf_build_set_property(MINIMAL_BUILD ON)
endif()
project(ink_trail)

if(INK_TRAIL_UVC)
    # The pinned component's single-size MJPEG descriptor otherwise advertises
    # a continuous 1..8 fps range. Compile a checked private descriptor copy;
    # never edit the managed dependency or invalidate its content manifest.
    if(CONFIG_UVC_CAM1_MULTI_FRAMESIZE OR NOT CONFIG_FRAMESIZE_QVGA OR
       NOT CONFIG_FORMAT_MJPEG_CAM1 OR NOT CONFIG_UVC_MODE_ISOC_CAM1 OR
       NOT CONFIG_UVC_CAM1_FRAMERATE EQUAL 8)
        message(FATAL_ERROR "Ink Trail UVC requires one MJPEG QVGA mode at 8 fps; remove stale sdkconfig.uvc or update its camera settings")
    endif()
    idf_component_get_property(uvc_dir espressif__usb_device_uvc COMPONENT_DIR)
    idf_component_get_property(tusb_lib espressif__tinyusb COMPONENT_LIB)
    idf_component_get_property(main_lib main COMPONENT_LIB)
    # IDF's early requirements scan does not inherit custom project options.
    # Declare this optional public-header dependency once its target exists.
    target_link_libraries(${main_lib} PRIVATE idf::ink_video)
    set(ink_descriptor_dir "${CMAKE_CURRENT_BINARY_DIR}/ink_uvc_descriptor")
    execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/scripts/configure-uvc-descriptor.py"
        --source "${uvc_dir}" --output "${ink_descriptor_dir}"
        RESULT_VARIABLE ink_descriptor_result)
    if(NOT ink_descriptor_result EQUAL 0)
        message(FATAL_ERROR "Could not configure the pinned Ink Trail UVC descriptor")
    endif()
    foreach(property SOURCES INTERFACE_SOURCES)
        get_target_property(descriptor_sources ${tusb_lib} ${property})
        if(descriptor_sources)
            list(FILTER descriptor_sources EXCLUDE REGEX "/tusb/usb_descriptors\\.c$")
            set_property(TARGET ${tusb_lib} PROPERTY ${property} "${descriptor_sources}")
        endif()
    endforeach()
    target_sources(${tusb_lib} PRIVATE "${ink_descriptor_dir}/usb_descriptors.c")
endif()
