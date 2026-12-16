cmake_minimum_required(VERSION 3.22)

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME gpsdo)

# Include toolchain file
include("cmake/gcc-arm-none-eabi.cmake")

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# The version is given when configuring, e.g. -DGPSDO_VERSION=1.0.0 (the release workflow
# passes the version entered when it is started). It is compiled into the firmware (Version
# screen) and stamped into the monitor page (gpsdo-monitor-x.y.z.html). Format x.y.z, at most
# 6 characters: the LCD shows it as "v" + version next to the status icon.
if(NOT DEFINED GPSDO_VERSION)
    message(FATAL_ERROR "GPSDO_VERSION must be given, e.g. -DGPSDO_VERSION=1.0.0")
endif()
string(LENGTH "${GPSDO_VERSION}" GPSDO_VERSION_LENGTH)
if(NOT GPSDO_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$" OR GPSDO_VERSION_LENGTH GREATER 6)
    message(FATAL_ERROR "GPSDO_VERSION must be x.y.z with at most 6 characters (got \"${GPSDO_VERSION}\")")
endif()

# Core project settings
project(${CMAKE_PROJECT_NAME} VERSION ${GPSDO_VERSION})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

message("Build type: " ${CMAKE_BUILD_TYPE})

# Define EEPROM_AUTO_SAVE
if(NOT DEFINED EEPROM_AUTO_SAVE)
  message(FATAL_ERROR "EEPROM_AUTO_SAVE must be defined (0 or 1)")
endif()

# Variant name used in the output file names, as in a release
if(EEPROM_AUTO_SAVE STREQUAL "1")
  add_compile_definitions(EEPROM_AUTO_SAVE=1)
  set(GPSDO_VARIANT AutoSave)
elseif(EEPROM_AUTO_SAVE STREQUAL "0")
  add_compile_definitions(EEPROM_AUTO_SAVE=0)
  set(GPSDO_VARIANT ManualSave)
else()
  message(FATAL_ERROR "EEPROM_AUTO_SAVE must be 0 or 1")
endif()


add_subdirectory(lib)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    src/main.c
    src/cal.c
    src/pccmd.c
    src/settings.c
    src/inindev.c
    src/eeprom.c
    src/frequency.c
    src/fwupdate.c
    src/gps.c
    src/int.c
    src/qerr.c
    src/temp.c
    src/menu.c
)


# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
)

target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    FIRMWARE_VERSION="${PROJECT_VERSION}"
)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx
    eeprom
    LCD
)

# Output file names are the release file names: gpsdo-<version>-<variant>.elf/.bin
set(OUTPUT_FILE_NAME "gpsdo-${PROJECT_VERSION}-${GPSDO_VARIANT}")

# Set the output filename for the executable target (.elf)
set_target_properties(${CMAKE_PROJECT_NAME} PROPERTIES 
    OUTPUT_NAME "${OUTPUT_FILE_NAME}"
)

# Generate '.bin' from the compiled '.elf'
add_custom_command(
    TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary --gap-fill 0xff $<TARGET_FILE:${CMAKE_PROJECT_NAME}> ${CMAKE_CURRENT_BINARY_DIR}/${OUTPUT_FILE_NAME}.bin
    COMMENT "Generating BIN file: ${OUTPUT_FILE_NAME}.bin"
)

# Join the monitor page sources into one self-contained gpsdo-monitor-<version>.html,
# stamped with the same version as the firmware so a matching pair is easy to recognize
set(MONITOR_SOURCE_DIR ${CMAKE_SOURCE_DIR}/tools/gpsdo-monitor)
set(MONITOR_OUTPUT ${CMAKE_BINARY_DIR}/gpsdo-monitor-${PROJECT_VERSION}.html)
add_custom_command(
    OUTPUT ${MONITOR_OUTPUT}
    COMMAND ${CMAKE_COMMAND}
        -DSRC_DIR=${MONITOR_SOURCE_DIR}
        -DOUTPUT=${MONITOR_OUTPUT}
        -DVERSION=${PROJECT_VERSION}
        -P ${CMAKE_SOURCE_DIR}/cmake/inline-monitor.cmake
    DEPENDS
        ${CMAKE_SOURCE_DIR}/cmake/inline-monitor.cmake
        ${MONITOR_SOURCE_DIR}/index.html
        ${MONITOR_SOURCE_DIR}/styles.css
        ${MONITOR_SOURCE_DIR}/app.js
        ${MONITOR_SOURCE_DIR}/terminal.js
        ${MONITOR_SOURCE_DIR}/gnss.js
        ${MONITOR_SOURCE_DIR}/firmware.js
        ${MONITOR_SOURCE_DIR}/calibration.js
        ${MONITOR_SOURCE_DIR}/help.js
        ${MONITOR_SOURCE_DIR}/settings.js
        ${MONITOR_SOURCE_DIR}/learn/dop.html
        ${MONITOR_SOURCE_DIR}/learn/nmea.html
        ${MONITOR_SOURCE_DIR}/learn/heights.html
    COMMENT "Generating monitor page: gpsdo-monitor-${PROJECT_VERSION}.html"
)
add_custom_target(gpsdo-monitor ALL DEPENDS ${MONITOR_OUTPUT})
