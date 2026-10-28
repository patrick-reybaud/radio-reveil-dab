set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

find_program(ARM_GCC arm-none-eabi-gcc PATHS /usr/local/arm-gnu-toolchain/bin REQUIRED)
get_filename_component(ARM_TOOLCHAIN_DIR ${ARM_GCC} DIRECTORY)

set(CMAKE_C_COMPILER   ${ARM_TOOLCHAIN_DIR}/arm-none-eabi-gcc)
set(CMAKE_CXX_COMPILER ${ARM_TOOLCHAIN_DIR}/arm-none-eabi-g++)
set(CMAKE_ASM_COMPILER ${ARM_TOOLCHAIN_DIR}/arm-none-eabi-gcc)
set(CMAKE_OBJCOPY      ${ARM_TOOLCHAIN_DIR}/arm-none-eabi-objcopy)
set(CMAKE_SIZE         ${ARM_TOOLCHAIN_DIR}/arm-none-eabi-size)

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_EXECUTABLE_SUFFIX .elf)
