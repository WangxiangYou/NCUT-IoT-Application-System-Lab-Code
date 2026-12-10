import os

# toolchains options
ARCH        ='risc-v'
CPU         =''
CROSS_TOOL  ='gcc'

if os.getenv('RTT_CC'):
    CROSS_TOOL = os.getenv('RTT_CC')

if CROSS_TOOL == 'gcc': 
    PLATFORM    = 'gcc'
    #EXEC_PATH   = r'C:\01_RT_Thread\tools\riscv32-esp-elf\esp-12.2.0_20230208\riscv32-esp-elf\bin'
    EXEC_PATH   = r'/home/rtt/riscv32-esp-elf/bin'
else:
    print('Please make sure your toolchains is GNU GCC!')
    exit(0)

BUILD = 'debug'

if PLATFORM == 'gcc':
    # toolchains
    PREFIX = 'riscv32-esp-elf-'
    CC = PREFIX + 'gcc'
    CXX = PREFIX + 'g++'
    AS = PREFIX + 'gcc'
    AR = PREFIX + 'ar'
    LINK = PREFIX + 'g++'
    TARGET_EXT = 'elf'
    SIZE = PREFIX + 'size'
    OBJDUMP = PREFIX + 'objdump'
    OBJCPY = PREFIX + 'objcopy'
    STRIP = PREFIX + 'strip'

    #DEVICE  = ' -nostartfiles -march=rv32imc_zicsr_zifencei --specs=nosys.specs '  # esp-12.2.0_20230208
    DEVICE  = ' -nostartfiles -march=rv32imc --specs=nosys.specs '    # esp-2022r1-11.2.0
    CFLAGS = DEVICE + '-gdwarf-4 -ggdb -Os '    
    AFLAGS =  ' -c' + DEVICE + ' -x assembler-with-cpp'
    LFLAGS = DEVICE + ' -Wl,--cref -Wl,--defsym=IDF_TARGET_ESP32C6=0 -Wl,--gc-sections,-Map=rtthread.map,-cref,-u,_start -T board/ld/memory.ld -T board/ld/sections.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.api.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.libgcc.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.newlib.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.newlib-normal.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.version.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.coexist.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.heap.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.net80211.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.pp.ld -T libraries/esp_rom/esp32c6/ld/esp32c6.rom.phy.ld -T libraries/soc/esp32c6/ld/esp32c6.peripherals.ld  -Wl,--wrap=_Unwind_SetEnableExceptionFdeSorting -Wl,--wrap=__register_frame_info_bases -Wl,--wrap=__register_frame_info -Wl,--wrap=__register_frame -Wl,--wrap=__register_frame_info_table_bases -Wl,--wrap=__register_frame_info_table -Wl,--wrap=__register_frame_table -Wl,--wrap=__deregister_frame_info_bases -Wl,--wrap=__deregister_frame_info -Wl,--wrap=_Unwind_Find_FDE -Wl,--wrap=_Unwind_GetGR -Wl,--wrap=_Unwind_GetCFA -Wl,--wrap=_Unwind_GetIP -Wl,--wrap=_Unwind_GetIPInfo -Wl,--wrap=_Unwind_GetRegionStart -Wl,--wrap=_Unwind_GetDataRelBase -Wl,--wrap=_Unwind_GetTextRelBase -Wl,--wrap=_Unwind_SetIP -Wl,--wrap=_Unwind_SetGR -Wl,--wrap=_Unwind_GetLanguageSpecificData -Wl,--wrap=_Unwind_FindEnclosingFunction -Wl,--wrap=_Unwind_Resume -Wl,--wrap=_Unwind_RaiseException -Wl,--wrap=_Unwind_DeleteException -Wl,--wrap=_Unwind_ForcedUnwind -Wl,--wrap=_Unwind_Resume_or_Rethrow -Wl,--wrap=_Unwind_Backtrace -Wl,--wrap=__cxa_call_unexpected -Wl,--wrap=__gxx_personality_v0  -Wl,--cref -Wl,--defsym=IDF_TARGET_ESP32C6=0'
    CXXFLAGS = CFLAGS 
    POST_ACTION = OBJCPY + ' -Oihex $TARGET rtthread.hex\n' + SIZE + ' $TARGET \n'
